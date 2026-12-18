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
#include <cmath>
#include <cstdint>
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

native_metric parse_metric(const std::string& metric) {
    if (metric == "shdi" || metric == "ShannonDiversity") return native_metric::shannon;
    if (metric == "intersp" || metric == "Interspersion") return native_metric::interspersion;
    if (metric == "area_am" || metric == "MeanPatchSize:area") return native_metric::area_am;
    if (metric == "area_mn" || metric == "MeanPatchSize:patch") return native_metric::area_mn;
    throw std::invalid_argument("unsupported moving-window metric: " + metric);
}

int window_cell_count(bool circular, double radius) {
    const int extent = static_cast<int>(std::floor(radius));
    if (!circular) return (2 * extent + 1) * (2 * extent + 1);
    int count = 0;
    for (int row = -extent; row <= extent; ++row) {
        const int half_width = static_cast<int>(
            std::sqrt(radius * radius - row * row));
        count += 2 * half_width + 1;
    }
    return count;
}

template<class MetricView, class CountView>
std::vector<double> collect_window_values(
    const MetricView& metric_view,
    const CountView& count_view,
    int rows,
    int cols,
    int required_count,
    const std::string& edge_mode,
    native_metric metric,
    double area_scale) {
    std::vector<double> values(static_cast<size_t>(rows) * cols, -9999.0);
    auto metric_iter = metric_view.begin();
    auto count_iter = count_view.begin();
    for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < cols; ++col, ++metric_iter, ++count_iter) {
            const auto valid_count = *count_iter;
            if (valid_count == 0 ||
                (edge_mode == "strict" && valid_count < required_count)) continue;
            const auto& cell = *metric_iter;
            if (!pronto::raster::recursive_is_initialized(cell)) continue;
            double value = static_cast<double>(
                pronto::raster::recursive_get_value(cell));
            if (metric == native_metric::area_mn ||
                metric == native_metric::area_am) {
                value *= area_scale;
            }
            values[row * cols + col] = value;
        }
    }
    return values;
}

template<class Raster, class RawRaster>
std::vector<double> evaluate_indicator_view(
    const Raster& valid_raster,
    const RawRaster& raw_raster,
    bool circular,
    double window_radius,
    int connectivity,
    bool has_nodata,
    int nodata,
    const std::string& edge_mode,
    native_metric metric,
    double area_scale) {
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
                required_count, edge_mode, metric, area_scale);
        }
        auto metric_view = pr::moving_window_indicator(
            valid_raster, pr::square(static_cast<int>(window_radius)),
            pr::shannon_diversity_generator{});
        auto count_view = pr::moving_window_indicator(
            valid_raster, pr::square(static_cast<int>(window_radius)),
            pr::count_generator<int, int>{});
        return collect_window_values(metric_view, count_view, rows, cols,
            required_count, edge_mode, metric, area_scale);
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
                required_count, edge_mode, metric, area_scale);
        }
        auto metric_view = pr::moving_window_indicator(
            raw_raster, pr::edge_square(static_cast<int>(window_radius)),
            pr::interspersion_generator<int>{
                has_nodata ? std::optional<int>{nodata} : std::nullopt});
        auto count_view = pr::moving_window_indicator(
            valid_raster, pr::square(static_cast<int>(window_radius)),
            pr::count_generator<int, int>{});
        return collect_window_values(metric_view, count_view, rows, cols,
            required_count, edge_mode, metric, area_scale);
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
                    required_count, edge_mode, metric, area_scale);
            }
            auto metric_view = pr::moving_window_indicator(
                valid_raster, pr::patch_circle(window_radius),
                pr::area_weighted_patch_size_generator{}, pr::rook_contiguity{});
            auto count_view = pr::moving_window_indicator(
                valid_raster, pr::circle(window_radius),
                pr::count_generator<int, int>{});
            return collect_window_values(metric_view, count_view, rows, cols,
                required_count, edge_mode, metric, area_scale);
        }
        if (connectivity == 8) {
            auto metric_view = pr::moving_window_indicator(
                valid_raster, pr::patch_square(static_cast<int>(window_radius)),
                pr::area_weighted_patch_size_generator{}, pr::queen_contiguity{});
            auto count_view = pr::moving_window_indicator(
                valid_raster, pr::square(static_cast<int>(window_radius)),
                pr::count_generator<int, int>{});
            return collect_window_values(metric_view, count_view, rows, cols,
                required_count, edge_mode, metric, area_scale);
        }
        auto metric_view = pr::moving_window_indicator(
            valid_raster, pr::patch_square(static_cast<int>(window_radius)),
            pr::area_weighted_patch_size_generator{}, pr::rook_contiguity{});
        auto count_view = pr::moving_window_indicator(
            valid_raster, pr::square(static_cast<int>(window_radius)),
            pr::count_generator<int, int>{});
        return collect_window_values(metric_view, count_view, rows, cols,
            required_count, edge_mode, metric, area_scale);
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
                required_count, edge_mode, metric, area_scale);
        }
        auto metric_view = pr::moving_window_indicator(
            valid_raster, pr::patch_circle(window_radius),
            pr::mean_patch_size_generator{}, pr::rook_contiguity{});
        auto count_view = pr::moving_window_indicator(
            valid_raster, pr::circle(window_radius),
            pr::count_generator<int, int>{});
        return collect_window_values(metric_view, count_view, rows, cols,
            required_count, edge_mode, metric, area_scale);
    }
    if (connectivity == 8) {
        auto metric_view = pr::moving_window_indicator(
            valid_raster, pr::patch_square(static_cast<int>(window_radius)),
            pr::mean_patch_size_generator{}, pr::queen_contiguity{});
        auto count_view = pr::moving_window_indicator(
            valid_raster, pr::square(static_cast<int>(window_radius)),
            pr::count_generator<int, int>{});
        return collect_window_values(metric_view, count_view, rows, cols,
            required_count, edge_mode, metric, area_scale);
    }
    auto metric_view = pr::moving_window_indicator(
        valid_raster, pr::patch_square(static_cast<int>(window_radius)),
        pr::mean_patch_size_generator{}, pr::rook_contiguity{});
    auto count_view = pr::moving_window_indicator(
        valid_raster, pr::square(static_cast<int>(window_radius)),
        pr::count_generator<int, int>{});
    return collect_window_values(metric_view, count_view, rows, cols,
        required_count, edge_mode, metric, area_scale);
}

template<class Raster>
std::vector<double> evaluate_raster(
    const Raster& raster,
    bool has_nodata,
    int nodata,
    bool circular,
    double window_radius,
    int connectivity,
    const std::string& edge_mode,
    native_metric metric,
    double area_scale) {
    namespace pr = pronto::raster;
    if (has_nodata) {
        auto valid_raster = pr::nodata_to_optional(raster, nodata);
        return evaluate_indicator_view(valid_raster, raster, circular, window_radius,
            connectivity, true, nodata, edge_mode, metric, area_scale);
    }
    auto valid_raster = pr::optionalize(raster);
    return evaluate_indicator_view(valid_raster, raster, circular, window_radius,
        connectivity, false, nodata, edge_mode, metric, area_scale);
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
    return pixel_bounds{
        std::clamp(static_cast<int>(std::floor(bounds[0])), 0, rows),
        std::clamp(static_cast<int>(std::floor(bounds[1])), 0, cols),
        std::clamp(static_cast<int>(std::ceil(bounds[2])), 0, rows),
        std::clamp(static_cast<int>(std::ceil(bounds[3])), 0, cols)
    };
}
}

NB_MODULE(_pronto_core, module)
{
    module.doc() = "Native core for pronto-raster";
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
        double area_scale) {
        namespace pr = pronto::raster;
        if (edge_mode != "strict" && edge_mode != "partial") {
            throw std::invalid_argument("edge_mode must be 'strict' or 'partial'");
        }
        if (shape_name != "square" && shape_name != "circle") {
            throw std::invalid_argument("window shape must be 'square' or 'circle'");
        }
        if (window_size < 0.0) {
            throw std::invalid_argument("window radius must not be negative");
        }
        const native_metric metric = parse_metric(metric_name);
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
            cols = source->GetRasterXSize();
            rows = source->GetRasterYSize();
            int has_band_nodata = 0;
            double source_nodata = band->GetNoDataValue(&has_band_nodata);
            const bool has_nodata = has_band_nodata != 0 || has_nodata_override;
            const double nodata_value = has_nodata_override
                ? nodata_override
                : (has_band_nodata ? source_nodata : 0.0);
            if (has_nodata && (!std::isfinite(nodata_value) ||
                               std::trunc(nodata_value) != nodata_value ||
                               nodata_value < std::numeric_limits<int>::min() ||
                               nodata_value > std::numeric_limits<int>::max())) {
                throw std::invalid_argument("NoData value must be an Int32 class value");
            }
            const int nodata = static_cast<int>(nodata_value);

            double geotransform[6];
            if (source->GetGeoTransform(geotransform) != CE_None) {
                geotransform[0] = 0.0;
                geotransform[1] = 1.0;
                geotransform[2] = 0.0;
                geotransform[3] = 0.0;
                geotransform[4] = 0.0;
                geotransform[5] = -1.0;
            }
            if (geotransform[2] != 0.0 || geotransform[4] != 0.0 ||
                geotransform[1] == 0.0 || geotransform[5] == 0.0) {
                throw std::invalid_argument(
                    "Rotated or degenerate raster geotransforms are not supported");
            }
            pixel_bounds source_pixels{0, 0, rows, cols};
            if (source_bounds.size() == 4) {
                source_pixels.row_min = std::clamp(
                    static_cast<int>(std::floor((geotransform[3] - source_bounds[3]) /
                                                -geotransform[5])), 0, rows);
                source_pixels.col_min = std::clamp(
                    static_cast<int>(std::floor((source_bounds[0] - geotransform[0]) /
                                                geotransform[1])), 0, cols);
                source_pixels.row_max = std::clamp(
                    static_cast<int>(std::ceil((geotransform[3] - source_bounds[1]) /
                                               -geotransform[5])), 0, rows);
                source_pixels.col_max = std::clamp(
                    static_cast<int>(std::ceil((source_bounds[2] - geotransform[0]) /
                                               geotransform[1])), 0, cols);
            }
            pixel_bounds target_pixels{0, 0, rows, cols};
            if (target_bounds.size() == 4) {
                target_pixels.row_min = std::clamp(
                    static_cast<int>(std::floor((geotransform[3] - target_bounds[3]) /
                                                -geotransform[5])), 0, rows);
                target_pixels.col_min = std::clamp(
                    static_cast<int>(std::floor((target_bounds[0] - geotransform[0]) /
                                                geotransform[1])), 0, cols);
                target_pixels.row_max = std::clamp(
                    static_cast<int>(std::ceil((geotransform[3] - target_bounds[1]) /
                                               -geotransform[5])), 0, rows);
                target_pixels.col_max = std::clamp(
                    static_cast<int>(std::ceil((target_bounds[2] - geotransform[0]) /
                                               geotransform[1])), 0, cols);
            }

            auto raw_raster = pr::make_gdalrasterdata_view<
                int, pr::iteration_type::multi_pass, pr::access::read_only>(band);
            auto domain_raster = raw_raster.sub_raster(
                source_pixels.row_min, source_pixels.col_min,
                source_pixels.row_max - source_pixels.row_min,
                source_pixels.col_max - source_pixels.col_min);
            output.assign(static_cast<size_t>(rows) * cols, -9999.0);
            auto computed = evaluate_raster(
                domain_raster, has_nodata, nodata, shape_name == "circle",
                window_size, connectivity, edge_mode, metric, area_scale);
            const int domain_rows = source_pixels.row_max - source_pixels.row_min;
            const int domain_cols = source_pixels.col_max - source_pixels.col_min;
            for (int row = 0; row < domain_rows; ++row) {
                for (int col = 0; col < domain_cols; ++col) {
                    const int output_row = source_pixels.row_min + row;
                    const int output_col = source_pixels.col_min + col;
                    if (output_row < target_pixels.row_min ||
                        output_row >= target_pixels.row_max ||
                        output_col < target_pixels.col_min ||
                        output_col >= target_pixels.col_max) continue;
                    output[static_cast<size_t>(output_row) * cols + output_col] =
                        computed[static_cast<size_t>(row) * domain_cols + col];
                }
            }

            if (!out_path.empty()) {
                GDALDriver* driver = GetGDALDriverManager()->GetDriverByName("GTiff");
                if (!driver) throw std::runtime_error("GDAL GeoTIFF driver is unavailable");
                GDALDataset* result = driver->Create(
                    out_path.c_str(), cols, rows, 1, GDT_Float64, nullptr);
                if (!result) throw std::runtime_error("Could not create output GeoTIFF");
                std::unique_ptr<GDALDataset, decltype(&GDALClose)> result_owner(result, &GDALClose);
                result->SetGeoTransform(geotransform);
                result->SetProjection(source->GetProjectionRef());
                GDALRasterBand* output_band = result->GetRasterBand(1);
                output_band->SetNoDataValue(-9999.0);
                output_band->SetDescription(metric_name.c_str());
                const CPLErr write_status = output_band->RasterIO(
                    GF_Write, 0, 0, cols, rows, output.data(),
                    cols, rows, GDT_Float64, 0, 0);
                if (write_status != CE_None) {
                    throw std::runtime_error("Could not write output GeoTIFF");
                }
            }
        }

        double* output_data = new double[output.size()];
        std::copy(output.begin(), output.end(), output_data);
        size_t shape[] = {static_cast<size_t>(rows), static_cast<size_t>(cols)};
        nb::capsule owner(output_data, [](void* ptr) noexcept {
            delete[] static_cast<double*>(ptr);
        });
        return nb::ndarray<nb::numpy, double>(
            output_data, 2, shape, owner);
    });
    module.def("_moving_window_array", [](
        nb::ndarray<nb::numpy, nb::ro, nb::c_contig, double,
                    nb::shape<-1, -1>> values_array,
        const std::string& metric_name,
        const std::string& shape_name,
        double window_size,
        int connectivity,
        const std::string& edge_mode,
        nb::object source_bounds_object,
        nb::object target_bounds_object,
        std::optional<double> nodata_value,
        double area_scale) {
        namespace pr = pronto::raster;
        const size_t rows = values_array.shape(0);
        const size_t cols = values_array.shape(1);
        if (rows == 0 || cols == 0) {
            throw std::invalid_argument("input raster must not be empty");
        }
        if (edge_mode != "strict" && edge_mode != "partial") {
            throw std::invalid_argument("edge_mode must be 'strict' or 'partial'");
        }
        bool has_nodata = nodata_value.has_value();
        if (shape_name != "square" && shape_name != "circle") {
            throw std::invalid_argument("window shape must be 'square' or 'circle'");
        }
        if (window_size < 0.0) {
            throw std::invalid_argument("window radius must not be negative");
        }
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
        std::vector<int> input_values(rows * cols, int_nodata);
        const double* input = values_array.data();
        for (size_t i = 0; i < rows * cols; ++i) {
            const size_t row = i / cols;
            const size_t col = i % cols;
            if (source && (static_cast<int>(row) < source->row_min ||
                           static_cast<int>(row) >= source->row_max ||
                           static_cast<int>(col) < source->col_min ||
                           static_cast<int>(col) >= source->col_max)) continue;
            const double value = input[i];
            if (std::isnan(value) || (has_nodata && value == source_nodata)) continue;
            if (!std::isfinite(value) || std::trunc(value) != value ||
                value < std::numeric_limits<int>::min() + 1.0 ||
                value > std::numeric_limits<int>::max()) {
                throw std::invalid_argument(
                    "landscape metric inputs must contain Int32 class values");
            }
            input_values[i] = static_cast<int>(value);
        }

        std::vector<double> output(rows * cols, -9999.0);
        {
            nb::gil_scoped_release release;
            GDALAllRegister();
            GDALDriver* mem_driver = GetGDALDriverManager()->GetDriverByName("MEM");
            if (!mem_driver) throw std::runtime_error("GDAL MEM driver is unavailable");
            GDALDataset* dataset = mem_driver->Create(
                "", static_cast<int>(cols), static_cast<int>(rows), 1, GDT_Int32, nullptr);
            if (!dataset) throw std::runtime_error("Could not create in-memory raster");
            std::unique_ptr<GDALDataset, decltype(&GDALClose)> dataset_owner(dataset, &GDALClose);
            GDALRasterBand* band = dataset->GetRasterBand(1);
            if (band->SetNoDataValue(int_nodata) != CE_None ||
                band->RasterIO(GF_Write, 0, 0, static_cast<int>(cols),
                               static_cast<int>(rows), input_values.data(),
                               static_cast<int>(cols), static_cast<int>(rows),
                               GDT_Int32, 0, 0) != CE_None) {
                throw std::runtime_error("Could not initialize in-memory raster");
            }
            auto raw_raster = pr::make_gdalrasterdata_view<
                int, pr::iteration_type::multi_pass, pr::access::read_only>(band);
            const pixel_bounds domain = source.value_or(
                pixel_bounds{0, 0, static_cast<int>(rows), static_cast<int>(cols)});
            auto domain_raster = raw_raster.sub_raster(
                domain.row_min, domain.col_min,
                domain.row_max - domain.row_min,
                domain.col_max - domain.col_min);
            auto computed = evaluate_raster(
                domain_raster, true, int_nodata, shape_name == "circle",
                window_size, connectivity, edge_mode, metric, area_scale);
            const int domain_rows = domain.row_max - domain.row_min;
            const int domain_cols = domain.col_max - domain.col_min;
            for (int row = 0; row < domain_rows; ++row) {
                for (int col = 0; col < domain_cols; ++col) {
                    const int output_row = domain.row_min + row;
                    const int output_col = domain.col_min + col;
                    if (target &&
                        (output_row < target->row_min || output_row >= target->row_max ||
                         output_col < target->col_min || output_col >= target->col_max)) {
                        continue;
                    }
                    output[static_cast<size_t>(output_row) * cols + output_col] =
                        computed[static_cast<size_t>(row) * domain_cols + col];
                }
            }
        }

        double* output_data = new double[output.size()];
        std::copy(output.begin(), output.end(), output_data);
        size_t shape[] = {rows, cols};
        nb::capsule owner(output_data, [](void* ptr) noexcept {
            delete[] static_cast<double*>(ptr);
        });
        return nb::ndarray<nb::numpy, double>(
            output_data, 2, shape, owner);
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
