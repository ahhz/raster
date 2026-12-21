//=======================================================================
// Copyright 2017
// Author: Alex Hagen-Zanker
// University of Surrey
//
// Distributed under the MIT Licence (http://opensource.org/licenses/MIT)
//=======================================================================

#include <pronto/raster/assign.h>
#include <pronto/raster/buffered_raster_view.h>
#include <pronto/raster/indicator/shannon_diversity.h>
#include <pronto/raster/io.h>
#include <pronto/raster/moving_window_indicator.h>
#include <pronto/raster/transform_raster_view.h>
#include <pronto/raster/type_erased_raster.h>

#include <benchmark/benchmark.h>
#include <cpl_conv.h>
#include <gdal.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace pr = pronto::raster;

namespace {
using pixel = std::uint8_t;

void check_gdal(CPLErr result, const char* operation)
{
  if (result != CE_None) {
    throw std::runtime_error(std::string(operation) + ": " + CPLGetLastErrorMsg());
  }
}

pixel input_value(int row, int col, int offset)
{
  return static_cast<pixel>(1 + (row * 3 + col * 5 + offset) % 6);
}

pixel output_value(pixel a, pixel b, pixel c)
{
  return static_cast<pixel>(3 * a + b * c);
}

struct pointwise {
  pixel operator()(pixel a, pixel b, pixel c) const { return output_value(a, b, c); }
};

struct raster_fixture
{
  explicit raster_fixture(int size)
    : size(size), a(pr::create_temp_casting<pixel>(size, size)),
      b(pr::create_temp_casting<pixel>(size, size)),
      c(pr::create_temp_casting<pixel>(size, size)),
      out(pr::create_temp_casting<pixel>(size, size))
  {
    fill(a.get_band(), 0);
    fill(b.get_band(), 2);
    fill(c.get_band(), 4);
  }

  void fill(const std::shared_ptr<GDALRasterBand>& band, int offset) const
  {
    std::vector<pixel> row(size);
    for (int y = 0; y < size; ++y) {
      for (int x = 0; x < size; ++x) row[x] = input_value(y, x, offset);
      check_gdal(band->RasterIO(GF_Write, 0, y, size, 1, row.data(),
        size, 1, GDT_Byte, 0, 0), "initializing input");
    }
    check_gdal(band->GetDataset()->FlushCache(), "flushing input dataset");
  }

  void check_output() const
  {
    std::vector<pixel> row(size);
    for (int y = 0; y < size; ++y) {
      check_gdal(out.get_band()->RasterIO(GF_Read, 0, y, size, 1, row.data(),
        size, 1, GDT_Byte, 0, 0), "checking output");
      for (int x = 0; x < size; ++x) {
        const auto expected = output_value(input_value(y, x, 0),
          input_value(y, x, 2), input_value(y, x, 4));
        if (row[x] != expected) {
          throw std::runtime_error("incorrect output at row " + std::to_string(y) +
            ", column " + std::to_string(x) + ": expected " +
            std::to_string(expected) + ", got " + std::to_string(row[x]));
        }
      }
    }
  }

  int size;
  pr::gdal_raster_view<pixel> a, b, c, out;
};

enum class reference_method { read_block, raster_io, locked_block };

class locked_block
{
public:
  locked_block(GDALRasterBand& band, int x, int y)
    : m_block(band.GetLockedBlockRef(x, y))
  {
    if (!m_block) throw std::runtime_error("could not lock GDAL block");
  }
  ~locked_block() { m_block->DropLock(); }
  locked_block(const locked_block&) = delete;
  locked_block& operator=(const locked_block&) = delete;
  pixel* data() const
  {
    auto* data = static_cast<pixel*>(m_block->GetDataRef());
    if (!data) throw std::runtime_error("GDAL block has no data");
    return data;
  }
  void mark_dirty() const { m_block->MarkDirty(); }

private:
  GDALRasterBlock* m_block;
};

void reference_assign(raster_fixture& fixture, reference_method method)
{
  auto a = fixture.a.get_band();
  auto b = fixture.b.get_band();
  auto c = fixture.c.get_band();
  auto out = fixture.out.get_band();
  int block_cols, block_rows;
  a->GetBlockSize(&block_cols, &block_rows);
  if (a->GetRasterDataType() != GDT_Byte) {
    throw std::runtime_error("reference inputs must have matching byte blocks");
  }
  for (const auto& band : {b, c, out}) {
    int cols, rows;
    band->GetBlockSize(&cols, &rows);
    if (cols != block_cols || rows != block_rows ||
        band->GetRasterDataType() != GDT_Byte) {
      throw std::runtime_error("reference inputs must have matching byte blocks");
    }
  }
  const auto block_size = static_cast<std::size_t>(block_cols) * block_rows;
  std::vector<pixel> va, vb, vc, result;
  if (method != reference_method::locked_block) {
    va.resize(block_size);
    vb.resize(block_size);
    vc.resize(block_size);
    result.resize(block_size);
  }

  for (int y = 0; y < fixture.size; y += block_rows) {
    for (int x = 0; x < fixture.size; x += block_cols) {
      const int cols = std::min(block_cols, fixture.size - x);
      const int rows = std::min(block_rows, fixture.size - y);
      if (method == reference_method::locked_block) {
        locked_block la(*a, x / block_cols, y / block_rows);
        locked_block lb(*b, x / block_cols, y / block_rows);
        locked_block lc(*c, x / block_cols, y / block_rows);
        locked_block lo(*out, x / block_cols, y / block_rows);
        const auto* pa = la.data();
        const auto* pb = lb.data();
        const auto* pc = lc.data();
        auto* destination = lo.data();
        for (int row = 0; row < rows; ++row) {
          for (int col = 0; col < cols; ++col) {
            const auto i = static_cast<std::size_t>(row) * block_cols + col;
            destination[i] = output_value(pa[i], pb[i], pc[i]);
          }
        }
        lo.mark_dirty();
        continue;
      }
      const auto read = [&](const std::shared_ptr<GDALRasterBand>& band,
                            std::vector<pixel>& data) {
        if (method == reference_method::read_block) {
          check_gdal(band->ReadBlock(x / block_cols, y / block_rows, data.data()),
            "reading block");
        } else {
          check_gdal(band->RasterIO(GF_Read, x, y, cols, rows, data.data(),
            cols, rows, GDT_Byte, 1, block_cols), "reading raster");
        }
      };
      read(a, va);
      read(b, vb);
      read(c, vc);
      std::fill(result.begin(), result.end(), pixel{});
      for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < cols; ++col) {
          const auto i = static_cast<std::size_t>(row) * block_cols + col;
          result[i] = output_value(va[i], vb[i], vc[i]);
        }
      }
      if (method == reference_method::read_block) {
        check_gdal(out->WriteBlock(x / block_cols, y / block_rows, result.data()),
          "writing block");
      } else {
        check_gdal(out->RasterIO(GF_Write, x, y, cols, rows, result.data(),
          cols, rows, GDT_Byte, 1, block_cols), "writing raster");
      }
    }
  }
}

enum class pronto_method { multipass, singlepass, blocked, uncasted, erased, buffered };

template<pr::iteration_type Iteration>
void pronto_assign(raster_fixture& fixture, pronto_method method)
{
  auto a = pr::make_casting_gdalrasterdata_view<pixel, Iteration, pr::access::read_only>(
    fixture.a.get_band());
  auto b = pr::make_casting_gdalrasterdata_view<pixel, Iteration, pr::access::read_only>(
    fixture.b.get_band());
  auto c = pr::make_casting_gdalrasterdata_view<pixel, Iteration, pr::access::read_only>(
    fixture.c.get_band());
  auto out = pr::make_casting_gdalrasterdata_view<pixel, Iteration, pr::access::read_write>(
    fixture.out.get_band());
  auto source = pr::transform(pointwise{}, a, b, c);
  if (method == pronto_method::blocked) {
    pr::assign_blocked(out, source);
  } else if (method == pronto_method::erased) {
    pr::assign(out, pr::erase_raster_type(source));
  } else if (method == pronto_method::buffered) {
    pr::assign(out, pr::buffer_raster<pixel>(source));
  } else {
    pr::assign(out, source);
  }
}

void uncasted_assign(raster_fixture& fixture)
{
  using input = pr::uncasted_gdal_raster_view<pixel, pr::iteration_type::single_pass,
    pr::access::read_only>;
  using output = pr::uncasted_gdal_raster_view<pixel, pr::iteration_type::single_pass,
    pr::access::read_write>;
  auto source = pr::transform(pointwise{}, input(fixture.a.get_band()),
    input(fixture.b.get_band()), input(fixture.c.get_band()));
  output out(fixture.out.get_band());
  pr::assign(out, source);
}

void flush_output(raster_fixture& fixture)
{
  CPLErrorReset();
  auto result = fixture.out.get_band()->FlushCache();
  if (result == CE_None && CPLGetLastErrorType() >= CE_Failure) result = CE_Failure;
  check_gdal(result, "flushing output");
}

template<class Operation>
void benchmark_assign(benchmark::State& state, Operation operation)
{
  try {
    raster_fixture fixture(static_cast<int>(state.range(0)));
    operation(fixture);
    flush_output(fixture);
    fixture.check_output();
    for (auto _ : state) {
      operation(fixture);
      flush_output(fixture);
      benchmark::ClobberMemory();
    }
    fixture.check_output();
    state.SetItemsProcessed(state.iterations() *
      static_cast<std::int64_t>(fixture.size) * fixture.size);
  } catch (const std::exception& error) {
    state.SkipWithError(error.what());
  }
}

static void BM_ReferenceReadBlock(benchmark::State& state)
{
  benchmark_assign(state, [](auto& fixture) {
    reference_assign(fixture, reference_method::read_block);
  });
}

static void BM_ReferenceRasterIO(benchmark::State& state)
{
  benchmark_assign(state, [](auto& fixture) {
    reference_assign(fixture, reference_method::raster_io);
  });
}

static void BM_ReferenceLockedBlock(benchmark::State& state)
{
  benchmark_assign(state, [](auto& fixture) {
    reference_assign(fixture, reference_method::locked_block);
  });
}

CPLErr vrt_pixel_function(void** sources, int count, void* output,
  int cols, int rows, GDALDataType source_type, GDALDataType output_type,
  int pixel_stride, int row_stride)
{
  if (count != 3) {
    CPLError(CE_Failure, CPLE_AppDefined, "expected three VRT source bands");
    return CE_Failure;
  }
  for (int row = 0; row < rows; ++row) {
    for (int col = 0; col < cols; ++col) {
      const int i = row * cols + col;
      const pixel value = output_value(static_cast<pixel>(SRCVAL(sources[0], source_type, i)),
        static_cast<pixel>(SRCVAL(sources[1], source_type, i)),
        static_cast<pixel>(SRCVAL(sources[2], source_type, i)));
      GDALCopyWords(&value, GDT_Byte, 0,
        static_cast<char*>(output) + row * row_stride + col * pixel_stride,
        output_type, pixel_stride, 1);
    }
  }
  return CE_None;
}

static void BM_ReferenceVRT(benchmark::State& state)
{
  try {
    raster_fixture fixture(static_cast<int>(state.range(0)));
    if (!GetGDALDriverManager()->GetDriverByName("VRT")) {
      state.SkipWithError("GDAL VRT driver is unavailable");
      return;
    }
    check_gdal(GDALAddDerivedBandPixelFunc("ProntoBenchmarkABC", vrt_pixel_function),
      "registering VRT pixel function");
    const auto dimension = std::to_string(fixture.size);
    std::string xml = "<VRTDataset rasterXSize=\"" + dimension +
      "\" rasterYSize=\"" + dimension +
      "\"><VRTRasterBand dataType=\"Byte\" band=\"1\" subClass=\"VRTDerivedRasterBand\">"
      "<PixelFunctionType>ProntoBenchmarkABC</PixelFunctionType>";
    for (const auto& band : {fixture.a.get_band(), fixture.b.get_band(), fixture.c.get_band()}) {
      std::unique_ptr<char, decltype(&CPLFree)> filename(
        CPLEscapeString(band->GetDataset()->GetDescription(), -1, CPLES_XML), &CPLFree);
      if (!filename) throw std::runtime_error("could not escape VRT source filename");
      xml += "<SimpleSource><SourceFilename relativeToVRT=\"0\">" +
        std::string(filename.get()) +
        "</SourceFilename><SourceBand>1</SourceBand><SrcRect xOff=\"0\" yOff=\"0\" xSize=\"" +
        dimension + "\" ySize=\"" + dimension +
        "\"/><DstRect xOff=\"0\" yOff=\"0\" xSize=\"" + dimension +
        "\" ySize=\"" + dimension + "\"/></SimpleSource>";
    }
    xml += "</VRTRasterBand></VRTDataset>";
    std::unique_ptr<GDALDataset, decltype(&GDALClose)> vrt(
      static_cast<GDALDataset*>(GDALOpen(xml.c_str(), GA_ReadOnly)), &GDALClose);
    if (!vrt) throw std::runtime_error(std::string("opening VRT: ") + CPLGetLastErrorMsg());
    auto* band = vrt->GetRasterBand(1);
    if (!band) throw std::runtime_error("VRT has no raster band");
    int block_cols, block_rows;
    fixture.out.get_band()->GetBlockSize(&block_cols, &block_rows);
    std::vector<pixel> data(static_cast<std::size_t>(block_cols) * block_rows);
    const auto operation = [&] {
      check_gdal(band->FlushCache(), "clearing VRT computed blocks");
      for (int y = 0; y < fixture.size; y += block_rows) {
        for (int x = 0; x < fixture.size; x += block_cols) {
          const int cols = std::min(block_cols, fixture.size - x);
          const int rows = std::min(block_rows, fixture.size - y);
          check_gdal(band->RasterIO(GF_Read, x, y, cols, rows, data.data(),
            cols, rows, GDT_Byte, 1, block_cols), "reading VRT");
          check_gdal(fixture.out.get_band()->RasterIO(GF_Write, x, y, cols, rows,
            data.data(), cols, rows, GDT_Byte, 1, block_cols), "writing VRT output");
        }
      }
      flush_output(fixture);
    };
    operation();
    fixture.check_output();
    for (auto _ : state) operation();
    state.SetItemsProcessed(state.iterations() *
      static_cast<std::int64_t>(fixture.size) * fixture.size);
  } catch (const std::exception& error) {
    state.SkipWithError(error.what());
  }
}

template<pronto_method Method>
static void BM_ProntoAssign(benchmark::State& state)
{
  benchmark_assign(state, [](auto& fixture) {
    if constexpr (Method == pronto_method::uncasted) {
      uncasted_assign(fixture);
    } else if constexpr (Method == pronto_method::multipass ||
                         Method == pronto_method::erased ||
                         Method == pronto_method::buffered) {
      pronto_assign<pr::iteration_type::multi_pass>(fixture, Method);
    } else {
      pronto_assign<pr::iteration_type::single_pass>(fixture, Method);
    }
  });
}

enum class buffered_input { uncasted, reused_gdal, cached_gdal, cached_expression };
enum class buffered_output { uncasted, reused_gdal, reused_gdal_singlepass };

using uncasted_output = pr::uncasted_gdal_raster_view<pixel,
  pr::iteration_type::multi_pass, pr::access::read_write>;

template<buffered_input Input, pr::iteration_type Iteration = pr::iteration_type::multi_pass,
  class Output>
void assign_buffered_inputs(raster_fixture& fixture, Output& out)
{
  using input = pr::uncasted_gdal_raster_view<pixel, Iteration, pr::access::read_only>;
  using casting = pr::gdal_raster_view<pixel, Iteration, pr::access::read_only>;
  if constexpr (Input == buffered_input::reused_gdal) {
    auto a = pr::buffer_raster<pixel, pr::access::read_only, Iteration>(input(fixture.a.get_band()));
    auto b = pr::buffer_raster<pixel, pr::access::read_only, Iteration>(input(fixture.b.get_band()));
    auto c = pr::buffer_raster<pixel, pr::access::read_only, Iteration>(input(fixture.c.get_band()));
    pr::assign(out, pr::transform(pointwise{}, a, b, c));
  } else if constexpr (Input == buffered_input::cached_gdal) {
    auto a = pr::buffer_raster<pixel, pr::access::read_only, Iteration>(casting(fixture.a.get_band()));
    auto b = pr::buffer_raster<pixel, pr::access::read_only, Iteration>(casting(fixture.b.get_band()));
    auto c = pr::buffer_raster<pixel, pr::access::read_only, Iteration>(casting(fixture.c.get_band()));
    pr::assign(out, pr::transform(pointwise{}, a, b, c));
  } else {
    auto source = pr::transform(pointwise{}, input(fixture.a.get_band()),
      input(fixture.b.get_band()), input(fixture.c.get_band()));
    if constexpr (Input == buffered_input::cached_expression) {
      pr::assign(out, pr::buffer_raster<pixel, pr::access::read_only, Iteration>(source));
    } else {
      pr::assign(out, source);
    }
  }
}

template<buffered_input Input, buffered_output Output>
static void BM_BufferedAssign(benchmark::State& state)
{
  benchmark_assign(state, [](auto& fixture) {
    uncasted_output destination(fixture.out.get_band());
    if constexpr (Output == buffered_output::reused_gdal) {
      auto out = pr::buffer_raster<pixel, pr::access::read_write>(destination);
      assign_buffered_inputs<Input>(fixture, out);
    } else if constexpr (Output == buffered_output::reused_gdal_singlepass) {
      auto out = pr::buffered_raster_view{destination, pr::read_write, pr::single_pass};
      assign_buffered_inputs<Input>(fixture, out);
    } else {
      assign_buffered_inputs<Input>(fixture, destination);
    }
  });
  state.counters["gdal_cache_bytes"] = static_cast<double>(GDALGetCacheMax64());
}

template<buffered_input Input, bool BufferedOutput>
static void BM_BufferedAssignSinglePass(benchmark::State& state)
{
  benchmark_assign(state, [](auto& fixture) {
    using output = pr::uncasted_gdal_raster_view<pixel,
      pr::iteration_type::single_pass, pr::access::read_write>;
    output destination(fixture.out.get_band());
    if constexpr (BufferedOutput) {
      auto out = pr::buffered_raster_view{destination, pr::read_write, pr::single_pass};
      assign_buffered_inputs<Input, pr::iteration_type::single_pass>(fixture, out);
    } else {
      assign_buffered_inputs<Input, pr::iteration_type::single_pass>(fixture, destination);
    }
  });
  state.counters["gdal_cache_bytes"] = static_cast<double>(GDALGetCacheMax64());
}

template<pr::iteration_type Iteration, class Source>
void benchmark_buffered_assign_warm(benchmark::State& state, raster_fixture& fixture,
  const Source& source)
{
  auto out = pr::buffer_raster<pixel, pr::access::read_write, Iteration>(
    uncasted_output(fixture.out.get_band()));
  const auto operation = [&] {
    pr::assign(out, source);
    check_gdal(out.flush(), "flushing buffered output");
    benchmark::ClobberMemory();
  };
  operation();
  fixture.check_output();
  for (auto _ : state) operation();
  fixture.check_output();
  state.SetItemsProcessed(state.iterations() *
    static_cast<std::int64_t>(fixture.size) * fixture.size);
  state.counters["gdal_cache_bytes"] = static_cast<double>(GDALGetCacheMax64());
}

template<buffered_input Input, pr::iteration_type Iteration = pr::iteration_type::multi_pass>
static void BM_BufferedAssignWarm(benchmark::State& state)
{
  static_assert(Input == buffered_input::cached_gdal ||
    Input == buffered_input::cached_expression);
  try {
    raster_fixture fixture(static_cast<int>(state.range(0)));
    using input = pr::uncasted_gdal_raster_view<pixel, Iteration, pr::access::read_only>;
    using casting = pr::gdal_raster_view<pixel, Iteration, pr::access::read_only>;
    if constexpr (Input == buffered_input::cached_gdal) {
      auto a = pr::buffer_raster<pixel, pr::access::read_only, Iteration>(casting(fixture.a.get_band()));
      auto b = pr::buffer_raster<pixel, pr::access::read_only, Iteration>(casting(fixture.b.get_band()));
      auto c = pr::buffer_raster<pixel, pr::access::read_only, Iteration>(casting(fixture.c.get_band()));
      auto source = pr::transform(pointwise{}, a, b, c);
      benchmark_buffered_assign_warm<Iteration>(state, fixture, source);
    } else {
      auto expression = pr::transform(pointwise{}, input(fixture.a.get_band()),
        input(fixture.b.get_band()), input(fixture.c.get_band()));
      auto source = pr::buffer_raster<pixel, pr::access::read_only, Iteration>(expression);
      benchmark_buffered_assign_warm<Iteration>(state, fixture, source);
    }
  } catch (const std::exception& error) {
    state.SkipWithError(error.what());
  }
}

template<class Raster>
double scan(const Raster& raster, int passes)
{
  double sum = 0;
  for (int pass = 0; pass < passes; ++pass) {
    for (auto value : raster) sum += static_cast<double>(value);
  }
  return sum;
}

template<class Source, class Buffered>
void check_equal(const Source& source, const Buffered& buffered)
{
  auto expected = source.begin();
  auto actual = buffered.begin();
  for (int i = 0; i < source.rows() * source.cols(); ++i, ++expected, ++actual) {
    const double a = *expected;
    const double b = *actual;
    if (!std::isfinite(a) || !std::isfinite(b) || std::abs(a - b) > 1e-10) {
      throw std::runtime_error("buffered result differs at pixel " + std::to_string(i));
    }
  }
}

enum class conversion_scan_method { direct, buffered_cached_source, buffered_native_blocks };

template<conversion_scan_method Method>
static void BM_GdalConversionScan(benchmark::State& state)
{
  try {
    const int size = static_cast<int>(state.range(0));
    auto file = pr::create_temp_casting<std::int16_t>(size, size);
    std::vector<std::int16_t> row(size);
    for (int y = 0; y < size; ++y) {
      for (int x = 0; x < size; ++x) {
        row[x] = static_cast<std::int16_t>((y * 3 + x * 5) % 600 - 300);
      }
      check_gdal(file.get_band()->RasterIO(GF_Write, 0, y, size, 1, row.data(),
        size, 1, GDT_Int16, 0, 0), "initializing conversion input");
    }
    check_gdal(file.get_band()->GetDataset()->FlushCache(), "flushing conversion input");
    auto dataset = std::shared_ptr<GDALDataset>(
      static_cast<GDALDataset*>(GDALOpen(
        file.get_band()->GetDataset()->GetDescription(), GA_ReadOnly)), GDALClose);
    if (!dataset) throw std::runtime_error("opening read-only conversion input failed");
    auto readonly_band = std::shared_ptr<GDALRasterBand>(dataset, dataset->GetRasterBand(1));
    if (!readonly_band) throw std::runtime_error("read-only conversion input has no band");
    using source_type = pr::gdal_raster_view<float, pr::iteration_type::single_pass,
      pr::access::read_only>;
    source_type reference(file.get_band());
    source_type source(Method == conversion_scan_method::buffered_native_blocks
      ? readonly_band : file.get_band());
    const double expected = scan(reference, 1);
    if constexpr (Method != conversion_scan_method::direct) {
      auto check = pr::buffered_raster_view{source, pr::single_pass};
      check_equal(reference, check);
    }
    check_gdal(reference.get_band()->FlushCache(), "clearing verification source blocks");
    for (auto _ : state) {
      if constexpr (Method == conversion_scan_method::direct) {
        benchmark::DoNotOptimize(scan(source, 1));
      } else {
        auto buffered = pr::buffered_raster_view{source, pr::single_pass};
        benchmark::DoNotOptimize(scan(buffered, 1));
      }
    }
    if (scan(source, 1) != expected) throw std::runtime_error("incorrect conversion input");
    state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(size) * size);
    state.counters["gdal_cache_bytes"] = static_cast<double>(GDALGetCacheMax64());
  } catch (const std::exception& error) {
    state.SkipWithError(error.what());
  }
}

enum class gdal_scan_method { direct, buffered };

template<gdal_scan_method Method, bool Uncasted,
  pr::iteration_type Iteration = pr::iteration_type::multi_pass>
static void BM_GdalViewScan(benchmark::State& state)
{
  try {
    raster_fixture fixture(static_cast<int>(state.range(0)));
    using source_type = std::conditional_t<Uncasted,
      pr::uncasted_gdal_raster_view<pixel, Iteration, pr::access::read_only>,
      pr::gdal_raster_view<pixel, Iteration, pr::access::read_only>>;
    source_type source(fixture.a.get_band());
    {
      auto buffered = pr::buffer_raster<pixel, pr::access::read_only, Iteration>(source);
      if ((buffered.get_band().get() == source.get_band().get()) != Uncasted) {
        throw std::runtime_error("buffered GDAL view used the wrong band-reuse path");
      }
      check_equal(source, buffered);
    }
    for (auto _ : state) {
      if constexpr (Method == gdal_scan_method::buffered) {
        auto buffered = pr::buffer_raster<pixel, pr::access::read_only, Iteration>(source);
        benchmark::DoNotOptimize(scan(buffered, 1));
      } else {
        benchmark::DoNotOptimize(scan(source, 1));
      }
    }
    state.SetItemsProcessed(state.iterations() *
      static_cast<std::int64_t>(source.rows()) * source.cols());
  } catch (const std::exception& error) {
    state.SkipWithError(error.what());
  }
}

enum class scan_method { direct, buffered_cold, direct_repeated, buffered_warm };

template<scan_method Method, pr::iteration_type Iteration, class Source>
void benchmark_scan(benchmark::State& state, const Source& source)
{
  constexpr int passes = Method == scan_method::buffered_warm ||
    Method == scan_method::direct_repeated ? 3 : 1;
  if constexpr (Method == scan_method::buffered_warm) {
    auto buffered = pr::buffer_raster<double, pr::access::read_only, Iteration>(source);
    check_equal(source, buffered);
    for (auto _ : state) {
      benchmark::DoNotOptimize(scan(buffered, passes));
    }
  } else {
    {
      auto check = pr::buffer_raster<double, pr::access::read_only, Iteration>(source);
      check_equal(source, check);
    }
    for (auto _ : state) {
      if constexpr (Method == scan_method::buffered_cold) {
        auto fresh = pr::buffer_raster<double, pr::access::read_only, Iteration>(source);
        benchmark::DoNotOptimize(scan(fresh, passes));
      } else {
        benchmark::DoNotOptimize(scan(source, passes));
      }
    }
  }
  state.SetItemsProcessed(state.iterations() * static_cast<std::int64_t>(source.rows()) *
    source.cols() * passes);
  state.counters["gdal_cache_bytes"] = static_cast<double>(GDALGetCacheMax64());
}

enum class window_shape { square, circle };

template<window_shape Shape, scan_method Method,
  pr::iteration_type Iteration = pr::iteration_type::multi_pass>
static void BM_ShannonScan(benchmark::State& state)
{
  try {
    raster_fixture fixture(static_cast<int>(state.range(0)));
    auto run = [&](auto window) {
      auto source = pr::moving_window_indicator(fixture.a, window,
        pr::shannon_diversity_generator{});
      benchmark_scan<Method, Iteration>(state, source);
    };
    if constexpr (Shape == window_shape::square) run(pr::square(3));
    else run(pr::circle(3));
  } catch (const std::exception& error) {
    state.SkipWithError(error.what());
  }
}

BENCHMARK(BM_ReferenceReadBlock)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK(BM_ReferenceRasterIO)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK(BM_ReferenceLockedBlock)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK(BM_ReferenceVRT)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_ProntoAssign, pronto_method::multipass)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_ProntoAssign, pronto_method::singlepass)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_ProntoAssign, pronto_method::blocked)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_ProntoAssign, pronto_method::uncasted)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_ProntoAssign, pronto_method::erased)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_ProntoAssign, pronto_method::buffered)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
#define BUFFERED_ASSIGN_BENCHMARKS(input) \
  BENCHMARK_TEMPLATE(BM_BufferedAssign, buffered_input::input, buffered_output::uncasted)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond); \
  BENCHMARK_TEMPLATE(BM_BufferedAssign, buffered_input::input, buffered_output::reused_gdal)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond); \
  BENCHMARK_TEMPLATE(BM_BufferedAssign, buffered_input::input, buffered_output::reused_gdal_singlepass)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond)

BUFFERED_ASSIGN_BENCHMARKS(uncasted);
BUFFERED_ASSIGN_BENCHMARKS(reused_gdal);
BUFFERED_ASSIGN_BENCHMARKS(cached_gdal);
BUFFERED_ASSIGN_BENCHMARKS(cached_expression);
#define BUFFERED_SINGLE_PASS_BENCHMARKS(input) \
  BENCHMARK_TEMPLATE(BM_BufferedAssignSinglePass, buffered_input::input, false)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond); \
  BENCHMARK_TEMPLATE(BM_BufferedAssignSinglePass, buffered_input::input, true)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond)

BUFFERED_SINGLE_PASS_BENCHMARKS(uncasted);
BUFFERED_SINGLE_PASS_BENCHMARKS(reused_gdal);
BUFFERED_SINGLE_PASS_BENCHMARKS(cached_gdal);
BUFFERED_SINGLE_PASS_BENCHMARKS(cached_expression);
BENCHMARK_TEMPLATE(BM_BufferedAssignWarm, buffered_input::cached_gdal)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_BufferedAssignWarm, buffered_input::cached_expression)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_BufferedAssignWarm, buffered_input::cached_gdal, pr::iteration_type::single_pass)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_BufferedAssignWarm, buffered_input::cached_expression, pr::iteration_type::single_pass)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_GdalViewScan, gdal_scan_method::direct, false)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_GdalViewScan, gdal_scan_method::buffered, false)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_GdalViewScan, gdal_scan_method::direct, true)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_GdalViewScan, gdal_scan_method::buffered, true)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_GdalViewScan, gdal_scan_method::direct, false, pr::iteration_type::single_pass)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_GdalViewScan, gdal_scan_method::buffered, false, pr::iteration_type::single_pass)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_GdalViewScan, gdal_scan_method::direct, true, pr::iteration_type::single_pass)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_GdalViewScan, gdal_scan_method::buffered, true, pr::iteration_type::single_pass)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_GdalConversionScan, conversion_scan_method::direct)->Arg(257)->Arg(512)->Arg(2048)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_GdalConversionScan, conversion_scan_method::buffered_cached_source)->Arg(257)->Arg(512)->Arg(2048)->UseRealTime()->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_GdalConversionScan, conversion_scan_method::buffered_native_blocks)->Arg(257)->Arg(512)->Arg(2048)->UseRealTime()->Unit(benchmark::kMillisecond);

#define SHANNON_BENCHMARKS(shape) \
  BENCHMARK_TEMPLATE(BM_ShannonScan, window_shape::shape, scan_method::direct)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond); \
  BENCHMARK_TEMPLATE(BM_ShannonScan, window_shape::shape, scan_method::buffered_cold)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond); \
  BENCHMARK_TEMPLATE(BM_ShannonScan, window_shape::shape, scan_method::direct_repeated)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond); \
  BENCHMARK_TEMPLATE(BM_ShannonScan, window_shape::shape, scan_method::buffered_warm)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond)

SHANNON_BENCHMARKS(square);
SHANNON_BENCHMARKS(circle);
#define SHANNON_SINGLE_PASS_BENCHMARKS(shape) \
  BENCHMARK_TEMPLATE(BM_ShannonScan, window_shape::shape, scan_method::buffered_cold, pr::iteration_type::single_pass)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond); \
  BENCHMARK_TEMPLATE(BM_ShannonScan, window_shape::shape, scan_method::buffered_warm, pr::iteration_type::single_pass)->Arg(257)->Arg(512)->UseRealTime()->Unit(benchmark::kMillisecond)

SHANNON_SINGLE_PASS_BENCHMARKS(square);
SHANNON_SINGLE_PASS_BENCHMARKS(circle);
}

BENCHMARK_MAIN();
