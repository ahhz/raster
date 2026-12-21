#include <nanobind/nanobind.h>
#include <nanobind/ndarray.h>
#include <nanobind/stl/optional.h>
#include <nanobind/stl/string.h>
#include <nanobind/stl/vector.h>
#include <pronto/raster/io.h>
#include <pronto/raster/moving_window_indicator.h>
#include <pronto/raster/nodata_transform.h>
#include <pronto/raster/indicator/area_weighted_patch_size.h>
#include <pronto/raster/indicator/count.h>
#include <pronto/raster/indicator/interspersion.h>
#include <pronto/raster/indicator/mean_patch_size.h>
#include <pronto/raster/indicator/shannon_diversity.h>
#include <proj.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include <limits>

namespace nb = nanobind;

namespace {
enum class native_metric { shannon, interspersion, area_mn, area_am };

struct pixel_bounds {
    int row_min = 0;
    int col_min = 0;
    int row_max = 0;
    int col_max = 0;
};

using dataset_ptr = std::unique_ptr<GDALDataset, decltype(&GDALClose)>;

class python_raster_buffer {
public:
    explicit python_raster_buffer(PyObject* object) {
        if (PyObject_GetBuffer(object, &m_view, PyBUF_FULL_RO) != 0)
            throw nb::python_error();
    }
    ~python_raster_buffer() { PyBuffer_Release(&m_view); }
    python_raster_buffer(const python_raster_buffer&) = delete;
    python_raster_buffer& operator=(const python_raster_buffer&) = delete;
    const Py_buffer& view() const { return m_view; }
private:
    Py_buffer m_view{};
};

enum class buffer_kind { unsigned_integer, signed_integer, floating };

struct buffer_format {
    GDALDataType storage_type;
    buffer_kind kind;
    int bytes;
    bool swap;
};

buffer_format describe_buffer(const Py_buffer& view) {
    std::string format = view.format ? view.format : "";
    bool swap = false;
    if (!format.empty() && (format[0] == '@' || format[0] == '=' ||
                            format[0] == '<' || format[0] == '>' || format[0] == '!')) {
        swap = ((format[0] == '>' || format[0] == '!') && std::endian::native == std::endian::little) ||
               (format[0] == '<' && std::endian::native == std::endian::big);
        format.erase(0, 1);
    }
    buffer_kind kind;
    if (format == "?" || format == "B" || format == "H" || format == "I" || format == "L" || format == "Q")
        kind = buffer_kind::unsigned_integer;
    else if (format == "b" || format == "h" || format == "i" || format == "l" || format == "q")
        kind = buffer_kind::signed_integer;
    else if (format == "e" || format == "f" || format == "d")
        kind = buffer_kind::floating;
    else throw std::invalid_argument("input raster dtype must be a real numeric type");
    const int bytes = static_cast<int>(view.itemsize);
    if (kind == buffer_kind::floating &&
        !((format == "e" && bytes == 2) || (format == "f" && bytes == 4) ||
          (format == "d" && bytes == 8))) {
        throw std::invalid_argument("unsupported floating-point raster dtype");
    }
    switch (bytes) {
        case 1: return {GDT_Byte, kind, bytes, false};
        case 2: return {GDT_UInt16, kind, bytes, swap};
        case 4: return {GDT_UInt32, kind, bytes, swap};
        case 8: return {GDT_UInt64, kind, bytes, swap};
        default: throw std::invalid_argument("unsupported numeric raster dtype");
    }
}

struct class_value {
    bool has_nodata = false;
    double nodata = 0;

    int operator()(double value) const {
        constexpr int missing = std::numeric_limits<int>::min();
        if (std::isnan(value) ||
            (has_nodata && (std::isnan(nodata) ? std::isnan(value) : value == nodata))) {
            return missing;
        }
        if (!std::isfinite(value) || std::trunc(value) != value ||
            value < missing + 1.0 || value > std::numeric_limits<int>::max()) {
            throw std::invalid_argument("landscape metric inputs must contain Int32 class values");
        }
        return static_cast<int>(value);
    }
};

double half_to_double(uint16_t bits) {
    // IEEE binary16 uses a 10-bit fraction and an exponent bias of 15.
    const unsigned exponent = (bits >> 10) & 0x1f;
    const unsigned fraction = bits & 0x3ff;
    double magnitude;
    if (exponent == 0x1f) {
        magnitude = fraction ? std::numeric_limits<double>::quiet_NaN()
                             : std::numeric_limits<double>::infinity();
    } else {
        const unsigned significand = fraction | (exponent ? 0x400 : 0);
        const int power = exponent ? static_cast<int>(exponent) - 25 : -24;
        magnitude = std::ldexp(static_cast<double>(significand), power);
    }
    return bits & 0x8000 ? -magnitude : magnitude;
}

struct buffer_class_value {
    buffer_format format;
    class_value convert;

    int operator()(uint64_t raw) const {
        if (format.swap) {
            uint64_t reversed = 0;
            for (int i = 0; i < format.bytes; ++i) {
                reversed = (reversed << 8) | (raw & 0xff);
                raw >>= 8;
            }
            raw = reversed;
        }
        double value;
        if (format.kind == buffer_kind::floating) {
            if (format.bytes == 2)
                value = half_to_double(static_cast<uint16_t>(raw));
            else if (format.bytes == 4)
                value = std::bit_cast<float>(static_cast<uint32_t>(raw));
            else
                value = std::bit_cast<double>(raw);
        } else if (format.kind == buffer_kind::signed_integer) {
            if (format.bytes == 1) value = std::bit_cast<int8_t>(static_cast<uint8_t>(raw));
            else if (format.bytes == 2) value = std::bit_cast<int16_t>(static_cast<uint16_t>(raw));
            else if (format.bytes == 4) value = std::bit_cast<int32_t>(static_cast<uint32_t>(raw));
            else value = static_cast<double>(std::bit_cast<int64_t>(raw));
        } else {
            value = static_cast<double>(raw);
        }
        return convert(value);
    }
};

dataset_ptr create_output_dataset(const std::string& path, int rows, int cols,
                                  const std::vector<double>& transform,
                                  const std::string& projection,
                                  const std::string& metric) {
    GDALDriver* driver = GetGDALDriverManager()->GetDriverByName("GTiff");
    if (!driver) throw std::runtime_error("GDAL GeoTIFF driver is unavailable");
    dataset_ptr dataset(driver->Create(path.c_str(), cols, rows, 1, GDT_Float64, nullptr),
                        &GDALClose);
    if (!dataset) throw std::runtime_error("Could not create output GeoTIFF");
    if (!transform.empty()) {
        if (transform.size() != 6) throw std::invalid_argument("geotransform must contain six values");
        double values[6];
        std::copy(transform.begin(), transform.end(), values);
        if (dataset->SetGeoTransform(values) != CE_None)
            throw std::runtime_error("Could not set output geotransform");
    }
    if (!projection.empty()) {
        OGRSpatialReference crs;
        if (crs.SetFromUserInput(projection.c_str()) != OGRERR_NONE ||
            dataset->SetSpatialRef(&crs) != CE_None)
            throw std::runtime_error("Could not set output projection");
    }
    GDALRasterBand* band = dataset->GetRasterBand(1);
    if (!band || band->SetNoDataValue(-9999.0) != CE_None || band->Fill(-9999.0) != CE_None)
        throw std::runtime_error("Could not initialize output GeoTIFF");
    band->SetDescription(metric.c_str());
    return dataset;
}

class output_writer {
public:
    output_writer(int cols, pixel_bounds domain, pixel_bounds target,
                  std::vector<double>* values, GDALRasterBand* band)
        : m_cols(cols), m_domain(domain), m_target(target), m_values(values),
          m_band(band), m_row(band ? domain.col_max - domain.col_min : 0, -9999.0) {}

    void operator()(int row, int col, double value) {
        const int output_row = m_domain.row_min + row;
        const int output_col = m_domain.col_min + col;
        if (output_row < m_target.row_min || output_row >= m_target.row_max ||
            output_col < m_target.col_min || output_col >= m_target.col_max) {
            value = -9999.0;
        }
        if (m_values) (*m_values)[static_cast<size_t>(output_row) * m_cols + output_col] = value;
        if (m_band) {
            m_row[col] = value;
            if (col + 1 == static_cast<int>(m_row.size()) &&
                m_band->RasterIO(GF_Write, m_domain.col_min, output_row,
                                 static_cast<int>(m_row.size()), 1, m_row.data(),
                                 static_cast<int>(m_row.size()), 1, GDT_Float64, 0, 0) != CE_None) {
                throw std::runtime_error("Could not write output GeoTIFF");
            }
        }
    }
private:
    int m_cols;
    pixel_bounds m_domain;
    pixel_bounds m_target;
    std::vector<double>* m_values;
    GDALRasterBand* m_band;
    std::vector<double> m_row;
};

native_metric parse_metric(const std::string& metric) {
    if (metric == "shdi" || metric == "ShannonDiversity") return native_metric::shannon;
    if (metric == "intersp" || metric == "Interspersion") return native_metric::interspersion;
    if (metric == "area_am" || metric == "MeanPatchSize:area") return native_metric::area_am;
    if (metric == "area_mn" || metric == "MeanPatchSize:patch") return native_metric::area_mn;
    throw std::invalid_argument("unsupported moving-window metric: " + metric);
}

int window_cell_count(bool circular, double radius) {
    if (!std::isfinite(radius) || radius < 0.0) {
        throw std::invalid_argument("window radius must be finite and non-negative");
    }
    if (std::floor(radius) >
        (static_cast<double>(std::numeric_limits<int>::max()) - 1.0) / 2.0) {
        throw std::invalid_argument("window contains too many cells");
    }
    const int extent = static_cast<int>(std::floor(radius));
    const std::int64_t side = 2 * static_cast<std::int64_t>(extent) + 1;
    if (side * side > std::numeric_limits<int>::max()) {
        throw std::invalid_argument("window contains too many cells");
    }
    if (!circular) return static_cast<int>(side * side);
    std::int64_t count = 0;
    for (int row = -extent; row <= extent; ++row) {
        const int half_width = static_cast<int>(
            std::sqrt(radius * radius - row * row));
        count += 2 * half_width + 1;
        if (count > std::numeric_limits<int>::max()) {
            throw std::invalid_argument("window contains too many cells");
        }
    }
    return static_cast<int>(count);
}

using result_sink = std::function<void(int, int, double)>;

template<class MetricView, class CountView>
void collect_window_values(
    const MetricView& metric_view,
    const CountView& count_view,
    int rows,
    int cols,
    int required_count,
    const std::string& edge_mode,
    native_metric metric,
    double area_scale,
    const result_sink& sink) {
    auto metric_iter = metric_view.begin();
    auto count_iter = count_view.begin();
    for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < cols; ++col, ++metric_iter, ++count_iter) {
            const auto valid_count = *count_iter;
            double value = -9999.0;
            if (valid_count != 0 &&
                (edge_mode != "strict" || valid_count >= required_count)) {
                const auto& cell = *metric_iter;
                if (pronto::raster::recursive_is_initialized(cell)) {
                    value = static_cast<double>(
                        pronto::raster::recursive_get_value(cell));
                    if (metric == native_metric::area_mn ||
                        metric == native_metric::area_am) {
                        value *= area_scale;
                    }
                }
            }
            sink(row, col, value);
        }
    }
}

template<class Raster, class RawRaster>
void evaluate_indicator_view(
    const Raster& valid_raster,
    const RawRaster& raw_raster,
    bool circular,
    double window_radius,
    int connectivity,
    bool has_nodata,
    int nodata,
    const std::string& edge_mode,
    native_metric metric,
    double area_scale,
    const result_sink& sink) {
    namespace pr = pronto::raster;
    const int rows = valid_raster.rows();
    const int cols = valid_raster.cols();
    const int required_count = window_cell_count(circular, window_radius);
    if (metric == native_metric::shannon) {
        if (circular) {
            auto metric_view = pr::moving_window_indicator(
                valid_raster, pr::circle(window_radius),
                pr::shannon_diversity_generator{});
            auto count_view = pr::moving_window_indicator(
                valid_raster, pr::circle(window_radius),
                pr::count_generator<int, int>{});
            return collect_window_values(metric_view, count_view, rows, cols,
                required_count, edge_mode, metric, area_scale, sink);
        }
        auto metric_view = pr::moving_window_indicator(
            valid_raster, pr::square(static_cast<int>(window_radius)),
            pr::shannon_diversity_generator{});
        auto count_view = pr::moving_window_indicator(
            valid_raster, pr::square(static_cast<int>(window_radius)),
            pr::count_generator<int, int>{});
        return collect_window_values(metric_view, count_view, rows, cols,
            required_count, edge_mode, metric, area_scale, sink);
    }
    if (metric == native_metric::interspersion) {
        if (circular) {
            auto metric_view = pr::moving_window_indicator(
                raw_raster, pr::edge_circle(window_radius),
                pr::interspersion_generator<int>{
                    has_nodata ? std::optional<int>{nodata} : std::nullopt});
            auto count_view = pr::moving_window_indicator(
                valid_raster, pr::circle(window_radius),
                pr::count_generator<int, int>{});
            return collect_window_values(metric_view, count_view, rows, cols,
                required_count, edge_mode, metric, area_scale, sink);
        }
        auto metric_view = pr::moving_window_indicator(
            raw_raster, pr::edge_square(static_cast<int>(window_radius)),
            pr::interspersion_generator<int>{
                has_nodata ? std::optional<int>{nodata} : std::nullopt});
        auto count_view = pr::moving_window_indicator(
            valid_raster, pr::square(static_cast<int>(window_radius)),
            pr::count_generator<int, int>{});
        return collect_window_values(metric_view, count_view, rows, cols,
            required_count, edge_mode, metric, area_scale, sink);
    }
    if (metric == native_metric::area_am) {
        if (circular) {
            if (connectivity == 8) {
                auto metric_view = pr::moving_window_indicator(
                    valid_raster, pr::patch_circle(window_radius),
                    pr::area_weighted_patch_size_generator{}, pr::queen_contiguity{});
                auto count_view = pr::moving_window_indicator(
                    valid_raster, pr::circle(window_radius),
                    pr::count_generator<int, int>{});
                return collect_window_values(metric_view, count_view, rows, cols,
                    required_count, edge_mode, metric, area_scale, sink);
            }
            auto metric_view = pr::moving_window_indicator(
                valid_raster, pr::patch_circle(window_radius),
                pr::area_weighted_patch_size_generator{}, pr::rook_contiguity{});
            auto count_view = pr::moving_window_indicator(
                valid_raster, pr::circle(window_radius),
                pr::count_generator<int, int>{});
            return collect_window_values(metric_view, count_view, rows, cols,
                required_count, edge_mode, metric, area_scale, sink);
        }
        if (connectivity == 8) {
            auto metric_view = pr::moving_window_indicator(
                valid_raster, pr::patch_square(static_cast<int>(window_radius)),
                pr::area_weighted_patch_size_generator{}, pr::queen_contiguity{});
            auto count_view = pr::moving_window_indicator(
                valid_raster, pr::square(static_cast<int>(window_radius)),
                pr::count_generator<int, int>{});
            return collect_window_values(metric_view, count_view, rows, cols,
                required_count, edge_mode, metric, area_scale, sink);
        }
        auto metric_view = pr::moving_window_indicator(
            valid_raster, pr::patch_square(static_cast<int>(window_radius)),
            pr::area_weighted_patch_size_generator{}, pr::rook_contiguity{});
        auto count_view = pr::moving_window_indicator(
            valid_raster, pr::square(static_cast<int>(window_radius)),
            pr::count_generator<int, int>{});
        return collect_window_values(metric_view, count_view, rows, cols,
            required_count, edge_mode, metric, area_scale, sink);
    }
    if (circular) {
        if (connectivity == 8) {
            auto metric_view = pr::moving_window_indicator(
                valid_raster, pr::patch_circle(window_radius),
                pr::mean_patch_size_generator{}, pr::queen_contiguity{});
            auto count_view = pr::moving_window_indicator(
                valid_raster, pr::circle(window_radius),
                pr::count_generator<int, int>{});
            return collect_window_values(metric_view, count_view, rows, cols,
                required_count, edge_mode, metric, area_scale, sink);
        }
        auto metric_view = pr::moving_window_indicator(
            valid_raster, pr::patch_circle(window_radius),
            pr::mean_patch_size_generator{}, pr::rook_contiguity{});
        auto count_view = pr::moving_window_indicator(
            valid_raster, pr::circle(window_radius),
            pr::count_generator<int, int>{});
        return collect_window_values(metric_view, count_view, rows, cols,
            required_count, edge_mode, metric, area_scale, sink);
    }
    if (connectivity == 8) {
        auto metric_view = pr::moving_window_indicator(
            valid_raster, pr::patch_square(static_cast<int>(window_radius)),
            pr::mean_patch_size_generator{}, pr::queen_contiguity{});
        auto count_view = pr::moving_window_indicator(
            valid_raster, pr::square(static_cast<int>(window_radius)),
            pr::count_generator<int, int>{});
        return collect_window_values(metric_view, count_view, rows, cols,
            required_count, edge_mode, metric, area_scale, sink);
    }
    auto metric_view = pr::moving_window_indicator(
        valid_raster, pr::patch_square(static_cast<int>(window_radius)),
        pr::mean_patch_size_generator{}, pr::rook_contiguity{});
    auto count_view = pr::moving_window_indicator(
        valid_raster, pr::square(static_cast<int>(window_radius)),
        pr::count_generator<int, int>{});
    return collect_window_values(metric_view, count_view, rows, cols,
        required_count, edge_mode, metric, area_scale, sink);
}

template<class Raster>
void evaluate_raster(
    const Raster& raster,
    bool has_nodata,
    int nodata,
    bool circular,
    double window_radius,
    int connectivity,
    const std::string& edge_mode,
    native_metric metric,
    double area_scale,
    const result_sink& sink) {
    namespace pr = pronto::raster;
    if (has_nodata) {
        auto valid_raster = pr::nodata_to_optional(raster, nodata);
        return evaluate_indicator_view(valid_raster, raster, circular, window_radius,
            connectivity, true, nodata, edge_mode, metric, area_scale, sink);
    }
    auto valid_raster = pr::optionalize(raster);
    return evaluate_indicator_view(valid_raster, raster, circular, window_radius,
        connectivity, false, nodata, edge_mode, metric, area_scale, sink);
}

std::vector<double> read_buffer_values(PyObject* values_array,
                                       size_t& rows, size_t& cols) {
    Py_buffer view {};
    if (PyObject_GetBuffer(values_array, &view, PyBUF_FULL_RO) != 0) {
        throw std::invalid_argument("input raster must support the buffer protocol");
    }
    if (view.ndim != 2) {
        PyBuffer_Release(&view);
        throw std::invalid_argument("input raster must be a two-dimensional array");
    }
    rows = static_cast<size_t>(view.shape[0]);
    cols = static_cast<size_t>(view.shape[1]);
    std::vector<double> values(rows * cols);
    const char* data = static_cast<const char*>(view.buf);
    const std::string format = view.format ? view.format : "";
    for (size_t row = 0; row < rows; ++row) {
        for (size_t col = 0; col < cols; ++col) {
            const char* ptr = data + row * view.strides[0] + col * view.strides[1];
            double value = 0.0;
            if (format == "d") value = *reinterpret_cast<const double*>(ptr);
            else if (format == "f") value = *reinterpret_cast<const float*>(ptr);
            else if (format == "q") value = static_cast<double>(*reinterpret_cast<const int64_t*>(ptr));
            else if (format == "l") value = static_cast<double>(*reinterpret_cast<const int32_t*>(ptr));
            else if (format == "i") value = static_cast<double>(*reinterpret_cast<const int32_t*>(ptr));
            else if (format == "h") value = static_cast<double>(*reinterpret_cast<const int16_t*>(ptr));
            else if (format == "b") value = static_cast<double>(*reinterpret_cast<const int8_t*>(ptr));
            else if (format == "Q") value = static_cast<double>(*reinterpret_cast<const uint64_t*>(ptr));
            else if (format == "L") value = static_cast<double>(*reinterpret_cast<const uint32_t*>(ptr));
            else if (format == "I") value = static_cast<double>(*reinterpret_cast<const uint32_t*>(ptr));
            else if (format == "H") value = static_cast<double>(*reinterpret_cast<const uint16_t*>(ptr));
            else if (format == "B") value = static_cast<double>(*reinterpret_cast<const uint8_t*>(ptr));
            else if (format == "?") value = static_cast<double>(*reinterpret_cast<const bool*>(ptr));
            else {
                PyBuffer_Release(&view);
                throw std::invalid_argument("input raster dtype must be numeric");
            }
            values[row * cols + col] = value;
        }
    }
    PyBuffer_Release(&view);
    return values;
}

std::optional<pixel_bounds> parse_pixel_bounds(const std::vector<double>& bounds,
                                               int rows, int cols) {
    if (bounds.empty()) return std::nullopt;
    if (bounds.size() != 4) throw std::invalid_argument("bounds must contain four values");
    if (!std::all_of(bounds.begin(), bounds.end(),
                     [](double value) { return std::isfinite(value); }) ||
        bounds[0] > bounds[2] || bounds[1] > bounds[3]) {
        throw std::invalid_argument("bounds must be finite and ordered");
    }
    const auto clamp_floor = [](double value, int limit) {
        const double rounded = std::floor(value);
        if (rounded <= 0.0) return 0;
        if (rounded >= limit) return limit;
        return static_cast<int>(rounded);
    };
    const auto clamp_ceil = [](double value, int limit) {
        const double rounded = std::ceil(value);
        if (rounded <= 0.0) return 0;
        if (rounded >= limit) return limit;
        return static_cast<int>(rounded);
    };
    return pixel_bounds{
        clamp_floor(bounds[0], rows),
        clamp_floor(bounds[1], cols),
        clamp_ceil(bounds[2], rows),
        clamp_ceil(bounds[3], cols)
    };
}

pixel_bounds parse_map_bounds(const std::vector<double>& bounds,
                              const double* geotransform,
                              int rows, int cols) {
    if (bounds.size() != 4 ||
        !std::all_of(bounds.begin(), bounds.end(),
                     [](double value) { return std::isfinite(value); }) ||
        bounds[0] > bounds[2] || bounds[1] > bounds[3]) {
        throw std::invalid_argument(
            "map bounds must contain four finite ordered values");
    }
    const double row_min = (geotransform[3] - bounds[3]) / -geotransform[5];
    const double col_min = (bounds[0] - geotransform[0]) / geotransform[1];
    const double row_max = (geotransform[3] - bounds[1]) / -geotransform[5];
    const double col_max = (bounds[2] - geotransform[0]) / geotransform[1];
    if (!std::isfinite(row_min) || !std::isfinite(col_min) ||
        !std::isfinite(row_max) || !std::isfinite(col_max)) {
        throw std::invalid_argument("map bounds exceed the supported coordinate range");
    }
    const auto clamp_floor = [](double value, int limit) {
        const double rounded = std::floor(value);
        if (rounded <= 0.0) return 0;
        if (rounded >= limit) return limit;
        return static_cast<int>(rounded);
    };
    const auto clamp_ceil = [](double value, int limit) {
        const double rounded = std::ceil(value);
        if (rounded <= 0.0) return 0;
        if (rounded >= limit) return limit;
        return static_cast<int>(rounded);
    };
    return pixel_bounds{
        clamp_floor(row_min, rows),
        clamp_floor(col_min, cols),
        clamp_ceil(row_max, rows),
        clamp_ceil(col_max, cols)
    };
}

bool supported_band_type(GDALDataType type) {
    switch (type) {
    case GDT_Byte:
    case GDT_Int16:
    case GDT_UInt16:
    case GDT_Int32:
    case GDT_UInt32:
    case GDT_Int64:
    case GDT_UInt64:
    case GDT_Float32:
    case GDT_Float64:
        return true;
    default:
        return false;
    }
}
}

NB_MODULE(_pronto_core, module)
{
    module.doc() = "Native core for pronto-raster";
    module.def("_raster_metadata", [](const std::string& path) {
        int rows, cols;
        std::vector<double> transform;
        std::string projection;
        {
            nb::gil_scoped_release release;
            GDALAllRegister();
            dataset_ptr dataset(static_cast<GDALDataset*>(GDALOpen(path.c_str(), GA_ReadOnly)),
                                &GDALClose);
            if (!dataset) throw std::runtime_error("Could not open raster for spatial metadata");
            rows = dataset->GetRasterYSize();
            cols = dataset->GetRasterXSize();
            double values[6];
            if (dataset->GetGeoTransform(values) == CE_None)
                transform.assign(values, values + 6);
            projection = dataset->GetProjectionRef();
        }
        return nb::make_tuple(rows, cols, transform, projection);
    });
    module.def("_configure_proj_data", [](const std::vector<std::string>& paths) {
        std::vector<const char*> search_paths;
        search_paths.reserve(paths.size() + 1);
        for (const auto& path : paths) {
            search_paths.push_back(path.c_str());
        }
        // Explicit paths take precedence over PROJ's compiled-in data directory.
        proj_context_set_search_paths(nullptr, static_cast<int>(search_paths.size()), search_paths.data());
        search_paths.push_back(nullptr);
        OSRSetPROJSearchPaths(search_paths.data());
    });
    module.def("_moving_window_file", [](
        const std::string& source_path,
        const std::string& out_path,
        const std::string& metric_name,
        const std::string& shape_name,
        double window_size,
        int connectivity,
        const std::string& edge_mode,
        const std::vector<double>& source_bounds,
        const std::vector<double>& target_bounds,
        std::optional<double> nodata_override_object,
        double area_scale,
        bool return_array,
        const std::vector<double>& output_transform,
        const std::string& output_projection,
        bool target_valid) -> nb::object {
        namespace pr = pronto::raster;
        if (edge_mode != "strict" && edge_mode != "partial") {
            throw std::invalid_argument("edge_mode must be 'strict' or 'partial'");
        }
        if (shape_name != "square" && shape_name != "circle") {
            throw std::invalid_argument("window shape must be 'square' or 'circle'");
        }
        window_cell_count(shape_name == "circle", window_size);
        const native_metric metric = parse_metric(metric_name);
        if (target_valid && !target_bounds.empty()) {
            throw std::invalid_argument(
                "target_bounds cannot be combined with target_bounds='valid'");
        }
        const bool has_nodata_override = nodata_override_object.has_value();
        const double nodata_override = nodata_override_object.value_or(0.0);
        int rows;
        int cols;
        std::vector<double> output;
        {
            nb::gil_scoped_release release;
            GDALAllRegister();
            GDALDataset* source = static_cast<GDALDataset*>(
                GDALOpen(source_path.c_str(), GA_ReadOnly));
            if (!source) throw std::runtime_error("Could not open source raster");
            std::unique_ptr<GDALDataset, decltype(&GDALClose)> source_owner(source, &GDALClose);
            GDALRasterBand* band = source->GetRasterBand(1);
            if (!band) throw std::runtime_error("Source raster has no raster band");
            if (!supported_band_type(band->GetRasterDataType())) {
                throw std::invalid_argument(
                    "file raster must use a supported real numeric GDAL data type");
            }
            cols = source->GetRasterXSize();
            rows = source->GetRasterYSize();
            int has_band_nodata = 0;
            double source_nodata = band->GetNoDataValue(&has_band_nodata);
            const bool has_nodata = has_band_nodata != 0 || has_nodata_override;
            const double nodata_value = has_nodata_override
                ? nodata_override
                : (has_band_nodata ? source_nodata : 0.0);
            constexpr int nodata = std::numeric_limits<int>::min();

            double geotransform[6];
            if (output_transform.size() == 6) {
                std::copy(output_transform.begin(), output_transform.end(), geotransform);
            } else if (source->GetGeoTransform(geotransform) != CE_None) {
                geotransform[0] = 0.0;
                geotransform[1] = 1.0;
                geotransform[2] = 0.0;
                geotransform[3] = 0.0;
                geotransform[4] = 0.0;
                geotransform[5] = -1.0;
            }
            if (!std::all_of(std::begin(geotransform), std::end(geotransform),
                             [](double value) { return std::isfinite(value); }) ||
                geotransform[2] != 0.0 || geotransform[4] != 0.0 ||
                geotransform[1] <= 0.0 || geotransform[5] >= 0.0) {
                throw std::invalid_argument(
                    "Only north-up, non-rotated raster geotransforms are supported");
            }
            pixel_bounds source_pixels{0, 0, rows, cols};
            if (!source_bounds.empty()) {
                source_pixels = parse_map_bounds(source_bounds, geotransform, rows, cols);
            }
            pixel_bounds target_pixels{0, 0, rows, cols};
            if (!target_bounds.empty()) {
                target_pixels = parse_map_bounds(target_bounds, geotransform, rows, cols);
            }
            if (target_valid) {
                const int radius = static_cast<int>(std::floor(window_size));
                target_pixels = pixel_bounds{
                    source_pixels.row_min + radius, source_pixels.col_min + radius,
                    source_pixels.row_max - radius, source_pixels.col_max - radius};
            }

            auto source_raster = pr::make_gdalrasterdata_view<
                double, pr::iteration_type::multi_pass, pr::access::read_only>(band);
            auto raw_raster = pr::transform(
                class_value{has_nodata, nodata_value}, source_raster);
            auto domain_raster = raw_raster.sub_raster(
                source_pixels.row_min, source_pixels.col_min,
                source_pixels.row_max - source_pixels.row_min,
                source_pixels.col_max - source_pixels.col_min);
            if (return_array) output.assign(static_cast<size_t>(rows) * cols, -9999.0);
            dataset_ptr result(nullptr, &GDALClose);
            if (!out_path.empty()) {
                const std::vector<double> transform = output_transform.empty()
                    ? std::vector<double>(geotransform, geotransform + 6) : output_transform;
                const std::string projection = output_projection.empty()
                    ? source->GetProjectionRef() : output_projection;
                result = create_output_dataset(out_path, rows, cols, transform, projection, metric_name);
            }
            if (source_pixels.row_min < source_pixels.row_max &&
                source_pixels.col_min < source_pixels.col_max) {
                output_writer writer(cols, source_pixels, target_pixels,
                                     return_array ? &output : nullptr,
                                     result ? result->GetRasterBand(1) : nullptr);
                evaluate_raster(domain_raster, true, nodata, shape_name == "circle",
                                window_size, connectivity, edge_mode, metric, area_scale,
                                std::ref(writer));
            }
        }

        if (!return_array) return nb::none();
        double* output_data = new double[output.size()];
        std::copy(output.begin(), output.end(), output_data);
        size_t shape[] = {static_cast<size_t>(rows), static_cast<size_t>(cols)};
        nb::capsule owner(output_data, [](void* ptr) noexcept {
            delete[] static_cast<double*>(ptr);
        });
        return nb::cast(nb::ndarray<nb::numpy, double>(output_data, 2, shape, owner));
    });
    module.def("_moving_window_array", [](
        nb::object values_array,
        const std::string& metric_name,
        const std::string& shape_name,
        double window_size,
        int connectivity,
        const std::string& edge_mode,
        nb::object source_bounds_object,
        nb::object target_bounds_object,
        std::optional<double> nodata_value,
        double area_scale,
        const std::string& out_path,
        const std::vector<double>& output_transform,
        const std::string& output_projection) -> nb::object {
        namespace pr = pronto::raster;
        python_raster_buffer buffer(values_array.ptr());
        const Py_buffer& input = buffer.view();
        if (input.ndim != 2 || !input.shape || !input.strides || input.suboffsets) {
            throw std::invalid_argument("input raster must be a two-dimensional strided array");
        }
        if (input.shape[0] <= 0 || input.shape[1] <= 0) {
            throw std::invalid_argument("input raster must not be empty");
        }
        if (input.shape[0] > std::numeric_limits<int>::max() ||
            input.shape[1] > std::numeric_limits<int>::max()) {
            throw std::invalid_argument("input raster dimensions exceed GDAL limits");
        }
        const size_t rows = static_cast<size_t>(input.shape[0]);
        const size_t cols = static_cast<size_t>(input.shape[1]);
        if ((rows > 1 && input.strides[0] == 0) ||
            (cols > 1 && input.strides[1] == 0)) {
            throw std::invalid_argument("broadcast raster dimensions with zero strides are not supported");
        }
        const buffer_format format = describe_buffer(input);
        if (edge_mode != "strict" && edge_mode != "partial") {
            throw std::invalid_argument("edge_mode must be 'strict' or 'partial'");
        }
        bool has_nodata = nodata_value.has_value();
        if (shape_name != "square" && shape_name != "circle") {
            throw std::invalid_argument("window shape must be 'square' or 'circle'");
        }
        window_cell_count(shape_name == "circle", window_size);
        std::vector<double> source_bounds =
            source_bounds_object.is_none()
                ? std::vector<double>{}
                : nb::cast<std::vector<double>>(source_bounds_object);
        std::vector<double> target_bounds =
            target_bounds_object.is_none()
                ? std::vector<double>{}
                : nb::cast<std::vector<double>>(target_bounds_object);
        auto source = parse_pixel_bounds(source_bounds, static_cast<int>(rows),
                                         static_cast<int>(cols));
        auto target = parse_pixel_bounds(target_bounds, static_cast<int>(rows),
                                         static_cast<int>(cols));
        native_metric metric = parse_metric(metric_name);
        constexpr int int_nodata = std::numeric_limits<int>::min();
        const double source_nodata = has_nodata ? *nodata_value : 0.0;
        const bool return_array = out_path.empty();
        std::vector<double> output;
        if (return_array) output.assign(rows * cols, -9999.0);
        {
            nb::gil_scoped_release release;
            GDALAllRegister();
            GDALDriver* mem_driver = GetGDALDriverManager()->GetDriverByName("MEM");
            if (!mem_driver) throw std::runtime_error("GDAL MEM driver is unavailable");
            GDALDataset* dataset = mem_driver->Create(
                "", static_cast<int>(cols), static_cast<int>(rows), 0, GDT_Unknown, nullptr);
            if (!dataset) throw std::runtime_error("Could not create in-memory raster");
            std::unique_ptr<GDALDataset, decltype(&GDALClose)> dataset_owner(dataset, &GDALClose);
            // CPLPrintPointer does not append a null terminator.
            char pointer[64]{};
            CPLPrintPointer(pointer, input.buf, sizeof(pointer));
            char** options = nullptr;
            options = CSLSetNameValue(options, "DATAPOINTER", pointer);
            options = CSLSetNameValue(options, "PIXELOFFSET", std::to_string(input.strides[1]).c_str());
            options = CSLSetNameValue(options, "LINEOFFSET", std::to_string(input.strides[0]).c_str());
            const CPLErr add_status = dataset->AddBand(format.storage_type, options);
            CSLDestroy(options);
            if (add_status != CE_None) throw std::runtime_error("Could not wrap in-memory raster");
            auto input_raster = pr::make_casting_gdalrasterdata_view<
                uint64_t, pr::iteration_type::multi_pass, pr::access::read_only>(
                    dataset->GetRasterBand(1), GDT_UInt64);
            auto raw_raster = pr::transform(
                buffer_class_value{format, class_value{has_nodata, source_nodata}}, input_raster);
            const pixel_bounds domain = source.value_or(
                pixel_bounds{0, 0, static_cast<int>(rows), static_cast<int>(cols)});
            auto domain_raster = raw_raster.sub_raster(
                domain.row_min, domain.col_min,
                domain.row_max - domain.row_min,
                domain.col_max - domain.col_min);
            dataset_ptr result(nullptr, &GDALClose);
            if (!return_array) {
                result = create_output_dataset(out_path, static_cast<int>(rows),
                    static_cast<int>(cols), output_transform, output_projection, metric_name);
            }
            if (domain.row_min < domain.row_max && domain.col_min < domain.col_max) {
                const pixel_bounds output_bounds = target.value_or(
                    pixel_bounds{0, 0, static_cast<int>(rows), static_cast<int>(cols)});
                output_writer writer(static_cast<int>(cols), domain, output_bounds,
                                     return_array ? &output : nullptr,
                                     result ? result->GetRasterBand(1) : nullptr);
                evaluate_raster(domain_raster, true, int_nodata, shape_name == "circle",
                                window_size, connectivity, edge_mode, metric, area_scale,
                                std::ref(writer));
            }
        }

        if (!return_array) return nb::none();
        double* output_data = new double[output.size()];
        std::copy(output.begin(), output.end(), output_data);
        size_t shape[] = {rows, cols};
        nb::capsule owner(output_data, [](void* ptr) noexcept {
            delete[] static_cast<double*>(ptr);
        });
        return nb::cast(nb::ndarray<nb::numpy, double>(output_data, 2, shape, owner));
    });
    module.def("_verify_runtime", [](const char* path, const char* proj_database) {
        using dataset_ptr = std::unique_ptr<GDALDataset, decltype(&GDALClose)>;

        GDALAllRegister();
        if (!GetGDALDriverManager()->GetDriverByName("GTiff")) {
            throw std::runtime_error("GDAL GeoTIFF driver is unavailable");
        }
        dataset_ptr dataset(
            pronto::raster::detail::create_compressed_gdaldataset(path, 1, 1, GDT_Byte),
            &GDALClose);
        if (!dataset || !dataset->GetRasterBand(1)) {
            throw std::runtime_error("Could not create a GeoTIFF dataset");
        }
        double geotransform[6] = {500000.0, 30.0, 0.0, 200000.0, 0.0, -30.0};
        if (dataset->SetGeoTransform(geotransform) != CE_None) {
            throw std::runtime_error("Could not set GeoTIFF geotransform");
        }
        OGRSpatialReference source_crs;
        if (source_crs.importFromEPSG(27700) != OGRERR_NONE) {
            throw std::runtime_error("Could not load EPSG:27700 from the PROJ database");
        }
        char* projection_wkt = nullptr;
        if (source_crs.exportToWkt(&projection_wkt) != OGRERR_NONE ||
            !projection_wkt) {
            throw std::runtime_error("Could not export GeoTIFF projection");
        }
        const CPLErr projection_status = dataset->SetProjection(projection_wkt);
        CPLFree(projection_wkt);
        if (projection_status != CE_None) {
            throw std::runtime_error("Could not set GeoTIFF projection");
        }

        unsigned char value = 42;
        if (dataset->GetRasterBand(1)->RasterIO(
                GF_Write, 0, 0, 1, 1, &value, 1, 1, GDT_Byte, 0, 0) != CE_None) {
            throw std::runtime_error("Could not write a GeoTIFF pixel");
        }
        dataset.reset();

        dataset.reset(static_cast<GDALDataset*>(GDALOpen(path, GA_ReadOnly)));
        value = 0;
        if (!dataset || !dataset->GetRasterBand(1) || dataset->GetRasterBand(1)->RasterIO(
                GF_Read, 0, 0, 1, 1, &value, 1, 1, GDT_Byte, 0, 0) != CE_None ||
            value != 42) {
            throw std::runtime_error("Could not read the GeoTIFF pixel");
        }

        std::unique_ptr<PJ_CONTEXT, decltype(&proj_context_destroy)> context(
            proj_context_create(), &proj_context_destroy);
        const char* database = context ? proj_context_get_database_path(context.get()) : nullptr;
        if (!database) {
            throw std::runtime_error("PROJ could not locate its database");
        }
        if (!std::filesystem::equivalent(database, proj_database)) {
            throw std::runtime_error(std::string("PROJ loaded a different database: ") + database);
        }

        OGRSpatialReference crs;
        if (crs.importFromEPSG(27700) != OGRERR_NONE) {
            throw std::runtime_error("Could not load EPSG:27700 from the PROJ database");
        }
    }, nb::call_guard<nb::gil_scoped_release>());
}
