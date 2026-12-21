//
//=======================================================================
// Copyright 20222
// Author: Alex Hagen-Zanker
// University of Surrey
//
// Distributed under the MIT Licence (http://opensource.org/licenses/MIT)
//=======================================================================
//
#define _SILENCE_TR1_NAMESPACE_DEPRECATION_WARNING
#include <pronto/raster/buffered_raster_view.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>

#include <pronto/raster/io.h>
#include <pronto/raster/raster.h>
#include <pronto/raster/moving_window_indicator.h>
#include <pronto/raster/indicator/mean.h>
#include <pronto/raster/indicator/edge_density.h>
#include <pronto/raster/indicator/interspersion.h>
#include <pronto/raster/indicator/shannon_diversity.h>
#include <pronto/raster/indicator/count.h>
#include <pronto/raster/nodata_transform.h>
#include <pronto/raster/patch_raster_transform.h>
#include <pronto/raster/gdal_block.h>
#include <pronto/raster/uniform_raster_view.h>

namespace pr = pronto::raster;

struct counting_transform {
  std::shared_ptr<int> evaluations;
  int operator()(int value) const {
    ++*evaluations;
    return value * 2;
  }
};

bool test_moving_window()
{
  int rows = 3;
  int cols = 2;
  auto a = pr::create_temp<int>(rows, cols);
  for (int i = 0; auto && v : a)
  {
    v = ++i;
  }

  auto w1 = pr::moving_window_indicator(a, pr::circle(1.5), pr::mean_generator<double>{});
  static_assert(pr::RasterConcept<decltype(w1)>);
  static_assert(std::ranges::input_range<decltype(w1)>);
  static_assert(!std::sized_sentinel_for<decltype(w1.begin()), decltype(w1.begin())>);
  static_assert(!pr::impls_decrement<decltype(w1.begin())>);
  static_assert(!pr::impls_advance<decltype(w1.begin())>);

  auto w2 = pr::moving_window_indicator(a, pr::square(1.5), pr::mean_generator<double>{});
  static_assert(pr::RasterConcept<decltype(w2)>);
  static_assert(std::ranges::input_range<decltype(w2)>);
  static_assert(!std::sized_sentinel_for<decltype(w2.begin()), decltype(w2.begin())>);

  auto w3 = pr::moving_window_indicator(a, pr::edge_circle(1.5), pr::edge_density_generator<int>{});
  static_assert(pr::RasterConcept<decltype(w3)>);
  static_assert(std::ranges::input_range<decltype(w3)>);
  static_assert(!std::sized_sentinel_for<decltype(w3.begin()), decltype(w3.begin())>);
  static_assert(std::input_iterator<decltype(std::get<0>(w3.m_rasters).begin())>);

  auto w4 = pr::moving_window_indicator(a, pr::edge_square(1.5), pr::edge_density_generator<int>{});
  static_assert(std::ranges::sized_range<decltype(w4)>);

//  template <class _Ty>
//  concept movable = is_object_v<_Ty>
//    && move_constructible<_Ty>
//    && assignable_from<_Ty&, _Ty>
//    && swappable<_Ty>;
  static_assert(std::move_constructible<decltype(w4)>);
  static_assert(std::assignable_from<decltype(w4)&, decltype(w4) >);

  static_assert(std::ranges::view<decltype(w4)>);

  static_assert(pr::RasterConcept<decltype(w4)>);
  static_assert(std::ranges::input_range<decltype(w4)>);
  static_assert(!std::sized_sentinel_for<decltype(w4.begin()), decltype(w4.begin())>);
  static_assert(!pr::impls_decrement<decltype(w4.begin())>);
  static_assert(!pr::impls_advance<decltype(w4.begin())>);

  auto transformed = pr::transform([](int value) { return value; }, a);
  static_assert(std::ranges::random_access_range<decltype(transformed)>);
  static_assert(pr::impls_decrement<decltype(transformed.begin())>);
  static_assert(pr::impls_advance<decltype(transformed.begin())>);
  if (transformed.end() - transformed.begin() != rows * cols) return false;
  auto iter = transformed.begin();
  iter += 2;
  --iter;
  EXPECT_EQ(iter - transformed.begin(), 1);

  return true;



}

TEST(RasterTest, MovingWindowIndicator) {
  EXPECT_TRUE(test_moving_window());
}

TEST(RasterTest, BufferedRasterCachesBlocksAndPreservesSubrasters) {
  constexpr int rows = 260;
  constexpr int cols = 259;
  auto raster = pr::create_temp<int>(rows, cols);
  std::vector<int> values(rows * cols);
  for (int i = 0; i < rows * cols; ++i) values[i] = i;
  ASSERT_EQ(raster.get_band()->RasterIO(GF_Write, 0, 0, cols, rows,
    values.data(), cols, rows, GDT_Int32, 0, 0, nullptr), CE_None);

  auto evaluations = std::make_shared<int>(0);
  auto source = pr::transform(counting_transform{evaluations}, raster);
  auto buffered = pr::buffer_raster<int>(source);
  static_assert(pr::RasterConcept<decltype(buffered)>);
  static_assert(std::ranges::random_access_range<decltype(buffered)>);
  static_assert(std::derived_from<decltype(buffered), pr::gdal_raster_view_base>);
  static_assert(std::same_as<pr::traits<decltype(buffered)>::value_type, int>);
  static_assert(std::same_as<decltype(buffered.begin()),
    pr::uncasted_gdal_raster_iterator<int, pr::iteration_type::multi_pass, pr::access::read_only>>);
  static_assert(!std::indirectly_writable<decltype(buffered.begin()), int>);
  static_assert(!pr::detail::buffered_pixel_type<bool>);
  static_assert(!pr::detail::buffered_pixel_type<std::optional<int>>);
  EXPECT_NE(buffered.get_band().get(), raster.get_band().get());
  EXPECT_EQ(*evaluations, 0);

  auto pixel = [&buffered](int row, int col) {
    auto cell = buffered.sub_raster(row, col, 1, 1);
    return static_cast<int>(*cell.begin());
  };
  EXPECT_EQ(pixel(2, 3), 2 * (2 * cols + 3));
  const int first_read = *evaluations;
  EXPECT_GT(first_read, 0);
  EXPECT_EQ(pixel(2, 4), 2 * (2 * cols + 4));
  EXPECT_EQ(*evaluations, first_read);
  EXPECT_EQ(pixel(259, 258), 2 * (259 * cols + 258));
  EXPECT_GT(*evaluations, first_read);
  EXPECT_EQ(pixel(2, 3), 2 * (2 * cols + 3));

  {
    auto region = buffered.sub_raster(126, 126, 5, 6);
    auto it = region.begin();
    for (int row = 0; row < region.rows(); ++row) {
      for (int col = 0; col < region.cols(); ++col, ++it) {
        EXPECT_EQ(static_cast<int>(*it), 2 * ((row + 126) * cols + col + 126));
      }
    }
    EXPECT_EQ(it, region.end());
  }
  const int before_flush = *evaluations;
  ASSERT_EQ(buffered.get_band()->FlushCache(), CE_None);
  EXPECT_EQ(pixel(2, 3), 2 * (2 * cols + 3));
  EXPECT_GT(*evaluations, before_flush);

  struct restore_cache_limit {
    GIntBig original = GDALGetCacheMax64();
    ~restore_cache_limit() { GDALSetCacheMax64(original); }
  } restore_limit;
  GDALSetCacheMax64(1);
  EXPECT_EQ(pixel(130, 130), 2 * (130 * cols + 130));
  const int before_revisit = *evaluations;
  EXPECT_EQ(pixel(2, 3), 2 * (2 * cols + 3));
  EXPECT_GT(*evaluations, before_revisit);
}

TEST(RasterTest, BufferedMovingWindowsKeepNeighborhoodContext) {
  constexpr int rows = 132;
  constexpr int cols = 133;
  auto raster = pr::create_temp<int>(rows, cols);
  std::vector<int> values(rows * cols);
  for (int row = 0; row < rows; ++row) {
    for (int col = 0; col < cols; ++col) {
      values[row * cols + col] = (row / 3 + col / 5) % 4;
    }
  }
  ASSERT_EQ(raster.get_band()->RasterIO(GF_Write, 0, 0, cols, rows,
    values.data(), cols, rows, GDT_Int32, 0, 0, nullptr), CE_None);

  auto check = [](auto source) {
    auto buffered = pr::buffer_raster<double>(source);
    std::vector<double> expected;
    for (double value : source) expected.push_back(value);
    ASSERT_EQ(expected.size(), rows * cols);
    auto result = buffered.begin();
    for (int i = 0; i < rows * cols; ++i, ++result) {
      EXPECT_NEAR(static_cast<double>(*result), expected[i], 1e-12) << i;
    }
    auto region = buffered.sub_raster(126, 126, 6, 7);
    auto it = region.begin();
    for (int row = 0; row < region.rows(); ++row) {
      for (int col = 0; col < region.cols(); ++col, ++it) {
        EXPECT_NEAR(static_cast<double>(*it),
          expected[(row + 126) * cols + col + 126], 1e-12);
      }
    }
  };
  check(pr::moving_window_indicator(raster, pr::square(2),
    pr::shannon_diversity_generator{}));
  check(pr::moving_window_indicator(raster, pr::circle(2),
    pr::shannon_diversity_generator{}));
  auto require_value = [](std::optional<double> value) { return value.value(); };
  check(pr::transform(require_value, pr::moving_window_indicator(raster,
    pr::edge_square(2), pr::edge_density_generator<int>{})));
  check(pr::transform(require_value, pr::moving_window_indicator(raster,
    pr::edge_circle(2), pr::edge_density_generator<int>{})));
}

TEST(RasterTest, BufferedRasterKeepsSourceAndDatasetAlive) {
  auto region = [] {
    auto source = pr::create_temp<int>(3, 3);
    auto it = source.begin();
    for (int value = 0; value < 9; ++value, ++it) *it = value;
    auto buffered = pr::buffer_raster<int>(source);
    return buffered.sub_raster(1, 1, 2, 2);
  }();
  auto it = region.begin();
  EXPECT_EQ(*it++, 4);
  EXPECT_EQ(*it++, 5);
  EXPECT_EQ(*it++, 7);
  EXPECT_EQ(*it, 8);

  auto incremented = pr::transform([](int value) { return value + 10; }, region);
  auto chained = pr::buffer_raster<int>(incremented);
  EXPECT_EQ(*chained.begin(), 14);

  pr::gdal_raster_view<int> empty;
  EXPECT_THROW(pr::buffer_raster<int>(empty), std::invalid_argument);
}

TEST(RasterTest, BufferedRasterConvertsGdalBandsAndPreservesSubrasters) {
  GDALAllRegister();
  auto* driver = GetGDALDriverManager()->GetDriverByName("MEM");
  ASSERT_NE(driver, nullptr);
  std::shared_ptr<GDALDataset> dataset(
    driver->Create("", 6, 4, 1, GDT_Int16, nullptr), GDALClose);
  ASSERT_NE(dataset, nullptr);
  double transform[]{10, 2, 0.5, 20, 0.25, -2};
  ASSERT_EQ(dataset->SetGeoTransform(transform), CE_None);
  auto band = std::shared_ptr<GDALRasterBand>(dataset, dataset->GetRasterBand(1));
  ASSERT_EQ(band->SetNoDataValue(-9999), CE_None);
  std::int16_t values[24];
  for (int i = 0; i < 24; ++i) values[i] = static_cast<std::int16_t>(i);
  ASSERT_EQ(band->RasterIO(GF_Write, 0, 0, 6, 4, values, 6, 4,
    GDT_Int16, 0, 0, nullptr), CE_None);

  auto source = pr::make_casting_gdalrasterdata_view<double, pr::iteration_type::single_pass,
    pr::access::read_write>(band).sub_raster(1, 2, 2, 3);
  auto buffered = pr::buffer_raster<double>(source);
  static_assert(!std::indirectly_writable<decltype(buffered.begin()), double>);
  EXPECT_NE(buffered.get_band().get(), band.get());
  EXPECT_EQ(buffered.get_band()->GetAccess(), GA_ReadOnly);
  EXPECT_EQ(buffered.get_band()->GetRasterDataType(), GDT_Float64);
  EXPECT_EQ(buffered.get_block_rows(), 2);
  EXPECT_EQ(buffered.get_block_cols(), 3);
  EXPECT_EQ(buffered.get_first_row(), 0);
  EXPECT_EQ(buffered.get_first_col(), 0);
  EXPECT_EQ(buffered.rows(), 2);
  EXPECT_EQ(buffered.cols(), 3);
  EXPECT_EQ(buffered.get_nodata_value(), std::optional<double>{-9999});

  double source_transform[6]{}, buffered_transform[6]{};
  ASSERT_EQ(source.get_geo_transform(source_transform), CE_None);
  ASSERT_EQ(buffered.get_geo_transform(buffered_transform), CE_None);
  for (int i = 0; i < 6; ++i) EXPECT_DOUBLE_EQ(buffered_transform[i], source_transform[i]);
  double gdal_transform[6]{};
  ASSERT_EQ(GDALGetGeoTransform(buffered.get_band()->GetDataset(), gdal_transform), CE_None);
  for (int i = 0; i < 6; ++i) EXPECT_DOUBLE_EQ(gdal_transform[i], source_transform[i]);
  const std::vector<double> expected{8, 9, 10, 14, 15, 16};
  auto it = buffered.begin();
  for (double value : expected) EXPECT_DOUBLE_EQ(*it++, value);
  EXPECT_EQ(it, buffered.end());

  auto nested = buffered.sub_raster(1, 1, 1, 2);
  EXPECT_EQ(nested.get_band().get(), buffered.get_band().get());
  EXPECT_EQ(nested.get_first_row(), 1);
  EXPECT_EQ(nested.get_first_col(), 1);
  auto nested_it = nested.begin();
  EXPECT_DOUBLE_EQ(*nested_it++, 15);
  EXPECT_DOUBLE_EQ(*nested_it, 16);

  auto readonly = pr::make_casting_gdalrasterdata_view<double, pr::iteration_type::multi_pass,
    pr::access::read_only>(band);
  auto readonly_buffered = pr::buffer_raster<double>(readonly);
  EXPECT_NE(readonly_buffered.get_band().get(), band.get());
  EXPECT_DOUBLE_EQ(*readonly_buffered.begin(), 0);

  auto same_type = pr::make_casting_gdalrasterdata_view<std::int16_t,
    pr::iteration_type::multi_pass, pr::access::read_only>(band);
  auto same_type_buffered = pr::buffer_raster<std::int16_t>(same_type);
  EXPECT_NE(same_type_buffered.get_band().get(), band.get());
  EXPECT_EQ(*(same_type_buffered.begin() + 8), 8);
}

TEST(RasterTest, BufferedGdalConversionBypassesNativeBlockCache) {
  struct source_band : GDALRasterBand {
    int reads = 0;
    bool fail = false;
    explicit source_band(GDALDataset* dataset) {
      poDS = dataset;
      nBand = 1;
      nRasterXSize = 269;
      nRasterYSize = 261;
      nBlockXSize = 19;
      nBlockYSize = 11;
      eDataType = GDT_Int16;
      eAccess = GA_ReadOnly;
    }
    double GetNoDataValue(int* success) override {
      if (success) *success = true;
      return -9999;
    }
    CPLErr IReadBlock(int bx, int by, void* data) override {
      ++reads;
      if (fail) {
        CPLError(CE_Failure, CPLE_AppDefined, "test source block failed");
        return CE_Failure;
      }
      auto* output = static_cast<std::int16_t*>(data);
      for (int row = 0; row < nBlockYSize; ++row) {
        for (int col = 0; col < nBlockXSize; ++col) {
          const int y = by * nBlockYSize + row;
          const int x = bx * nBlockXSize + col;
          output[row * nBlockXSize + col] =
            static_cast<std::int16_t>((y * nRasterXSize + x) % 600 - 300);
        }
      }
      return CE_None;
    }
  };
  struct source_dataset : GDALDataset {
    source_dataset() {
      nRasterXSize = 269;
      nRasterYSize = 261;
      eAccess = GA_ReadOnly;
      SetBand(1, new source_band(this));
    }
  };
  auto dataset = std::shared_ptr<source_dataset>(new source_dataset,
    [](source_dataset* ds) { GDALClose(ds); });
  auto band = std::shared_ptr<GDALRasterBand>(dataset, dataset->GetRasterBand(1));
  auto* counted = static_cast<source_band*>(band.get());
  using source_type = pr::gdal_raster_view<double, pr::iteration_type::single_pass,
    pr::access::read_only>;
  auto source = source_type(band).sub_raster(7, 9, 250, 255);
  auto buffered = pr::buffered_raster_view{source, pr::single_pass};
  EXPECT_EQ(buffered.get_nodata_value(), std::optional<double>{-9999});
  {
    auto it = buffered.begin();
    for (int row = 0; row < source.rows(); ++row) {
      for (int col = 0; col < source.cols(); ++col, ++it) {
        const double expected = ((row + 7) * 269 + col + 9) % 600 - 300;
        ASSERT_DOUBLE_EQ(*it, expected) << row << ", " << col;
      }
    }
    EXPECT_EQ(it, buffered.end());
  }
  EXPECT_GT(counted->reads, 0);
  const int reads = counted->reads;
  EXPECT_DOUBLE_EQ(*buffered.begin(), (7 * 269 + 9) % 600 - 300);
  EXPECT_EQ(counted->reads, reads);
  auto* native_block = band->TryGetLockedBlockRef(0, 0);
  EXPECT_EQ(native_block, nullptr);
  if (native_block) native_block->DropLock();

  ASSERT_EQ(buffered.get_band()->FlushCache(), CE_None);
  counted->fail = true;
  CPLPushErrorHandler(CPLQuietErrorHandler);
  EXPECT_THROW((void)*buffered.begin(), pr::reading_from_raster_failed);
  CPLPopErrorHandler();
  counted->fail = false;
}

TEST(RasterTest, BufferedGdalConversionPreservesUnflushedWrites) {
  auto source = pr::create_temp_casting<double>(260, 260, GDT_Int16);
  {
    auto it = source.begin();
    *it = 123;
  }
  using readonly_source = pr::gdal_raster_view<double, pr::iteration_type::single_pass,
    pr::access::read_only>;
  auto buffered = pr::buffered_raster_view{readonly_source(source.get_band()), pr::single_pass};
  EXPECT_DOUBLE_EQ(*buffered.begin(), 123);
}

TEST(RasterTest, BufferedGdalConversionUsesExistingCastSemantics) {
  const auto path = pr::detail::get_temp_tiff_path();
  {
    auto file = pr::create<float>(path, 260, 260);
    float values[]{1.8f, -1.8f};
    ASSERT_EQ(file.get_band()->RasterIO(GF_Write, 0, 0, 2, 1, values, 2, 1,
      GDT_Float32, 0, 0, nullptr), CE_None);
  }
  {
    auto dataset = std::shared_ptr<GDALDataset>(
      static_cast<GDALDataset*>(GDALOpen(path.string().c_str(), GA_ReadOnly)), GDALClose);
    ASSERT_NE(dataset, nullptr);
    auto band = std::shared_ptr<GDALRasterBand>(dataset, dataset->GetRasterBand(1));
    using source_type = pr::gdal_raster_view<int, pr::iteration_type::single_pass,
      pr::access::read_only>;
    auto buffered = pr::buffered_raster_view{source_type(band), pr::single_pass};
    auto it = buffered.begin();
    EXPECT_EQ(*it++, 1);
    EXPECT_EQ(*it, -1);
    auto* native_block = band->TryGetLockedBlockRef(0, 0);
    EXPECT_EQ(native_block, nullptr);
    if (native_block) native_block->DropLock();
  }
  EXPECT_TRUE(std::filesystem::remove(path));
}

TEST(RasterTest, BufferedGdalConversionSupportsNativeNumericTypes) {
  struct source_band : GDALRasterBand {
    source_band(GDALDataset* dataset, GDALDataType type, int block_size) {
      poDS = dataset;
      nBand = 1;
      nRasterXSize = nRasterYSize = 8;
      nBlockXSize = nBlockYSize = block_size;
      eDataType = type;
      eAccess = GA_ReadOnly;
    }
    CPLErr IReadBlock(int, int, void* data) override {
      std::vector<std::int32_t> values(nBlockXSize * nBlockYSize, 11);
      GDALCopyWords(values.data(), GDT_Int32, sizeof(std::int32_t), data,
        eDataType, GDALGetDataTypeSizeBytes(eDataType), static_cast<int>(values.size()));
      return CE_None;
    }
  };
  struct source_dataset : GDALDataset {
    source_dataset(GDALDataType type, int block_size) {
      nRasterXSize = nRasterYSize = 8;
      eAccess = GA_ReadOnly;
      SetBand(1, new source_band(this, type, block_size));
    }
  };
  const std::array types{GDT_Byte, GDT_Int16, GDT_UInt16, GDT_Int32, GDT_UInt32,
    GDT_Int64, GDT_UInt64, GDT_Float32, GDT_Float64};
  for (auto type : types) {
    SCOPED_TRACE(GDALGetDataTypeName(type));
    auto dataset = std::shared_ptr<source_dataset>(new source_dataset(type, 4),
      [](source_dataset* ds) { GDALClose(ds); });
    auto band = std::shared_ptr<GDALRasterBand>(dataset, dataset->GetRasterBand(1));
    auto buffered = pr::buffered_raster_view{
      pr::gdal_raster_view<double, pr::iteration_type::single_pass, pr::access::read_only>(band),
      pr::single_pass};
    EXPECT_DOUBLE_EQ(*buffered.begin(), 11);
    auto* cached = band->TryGetLockedBlockRef(0, 0);
    EXPECT_EQ(cached, nullptr);
    if (cached) cached->DropLock();
  }

  auto dataset = std::shared_ptr<source_dataset>(new source_dataset(GDT_Int16, 8),
    [](source_dataset* ds) { GDALClose(ds); });
  auto band = std::shared_ptr<GDALRasterBand>(dataset, dataset->GetRasterBand(1));
  auto buffered = pr::buffer_raster<double>(pr::gdal_raster_view<double>(band));
  EXPECT_DOUBLE_EQ(*buffered.begin(), 11);
  auto* cached = band->TryGetLockedBlockRef(0, 0);
  ASSERT_NE(cached, nullptr);
  cached->DropLock();
}

TEST(RasterTest, BufferedRasterReusesUncastedGdalBand) {
  GDALAllRegister();
  auto* driver = GetGDALDriverManager()->GetDriverByName("MEM");
  ASSERT_NE(driver, nullptr);
  std::weak_ptr<GDALDataset> owner;
  pr::buffered_raster_view<std::int16_t> retained;
  {
    std::shared_ptr<GDALDataset> dataset(
      driver->Create("", 6, 4, 1, GDT_Int16, nullptr), GDALClose);
    ASSERT_NE(dataset, nullptr);
    owner = dataset;
    double transform[]{10, 2, 0.5, 20, 0.25, -2};
    ASSERT_EQ(dataset->SetGeoTransform(transform), CE_None);
    auto band = std::shared_ptr<GDALRasterBand>(dataset, dataset->GetRasterBand(1));
    std::int16_t values[24];
    for (int i = 0; i < 24; ++i) values[i] = static_cast<std::int16_t>(i);
    values[0] = -9999;
    ASSERT_EQ(band->RasterIO(GF_Write, 0, 0, 6, 4, values, 6, 4,
      GDT_Int16, 0, 0, nullptr), CE_None);

    using source_type = pr::uncasted_gdal_raster_view<std::int16_t,
      pr::iteration_type::single_pass, pr::access::read_only>;
    auto source = source_type(band).sub_raster(1, 2, 2, 3);
    EXPECT_FALSE(source.get_nodata_value());
    ASSERT_EQ(band->SetNoDataValue(-9999), CE_None);
    EXPECT_EQ(source.get_nodata_value(), std::optional<std::int16_t>{-9999});
    retained = pr::buffer_raster<std::int16_t>(source);
    static_assert(!std::indirectly_writable<decltype(retained.begin()), std::int16_t>);
    EXPECT_EQ(retained.get_band().get(), band.get());
    EXPECT_EQ(retained.get_first_row(), 1);
    EXPECT_EQ(retained.get_first_col(), 2);
    EXPECT_EQ(retained.rows(), 2);
    EXPECT_EQ(retained.cols(), 3);
    EXPECT_EQ(retained.get_nodata_value(), std::optional<std::int16_t>{-9999});
    double actual[6]{}, expected_transform[6]{};
    ASSERT_EQ(source.get_geo_transform(expected_transform), CE_None);
    ASSERT_EQ(retained.get_geo_transform(actual), CE_None);
    for (int i = 0; i < 6; ++i) EXPECT_DOUBLE_EQ(actual[i], expected_transform[i]);
    const std::vector<std::int16_t> expected{8, 9, 10, 14, 15, 16};
    auto it = retained.begin();
    for (auto value : expected) EXPECT_EQ(*it++, value);
    EXPECT_EQ(it, retained.end());
    auto nested = retained.sub_raster(1, 1, 1, 2);
    EXPECT_EQ(nested.get_band().get(), band.get());
    EXPECT_EQ(*nested.begin(), 15);

    using nodata_view = pr::nodata_transformed_view<pr::buffered_raster_view<std::int16_t,
      pr::access::read_only, pr::iteration_type::single_pass>>;
    auto variant = pr::open_variant_typed<std::int16_t,
      pr::iteration_type::single_pass, pr::access::read_only>(band);
    ASSERT_TRUE(std::holds_alternative<nodata_view>(variant));
    EXPECT_EQ(*std::get<nodata_view>(variant).begin(), std::nullopt);

    pr::uncasted_gdal_raster_view<std::int16_t> writable(band);
    EXPECT_EQ(pr::buffer_raster<std::int16_t>(writable).get_band().get(), band.get());
    pr::uncasted_gdal_raster_view<std::uint16_t,
      pr::iteration_type::single_pass, pr::access::read_only> wrong_type(band);
    EXPECT_THROW(pr::buffer_raster<std::uint16_t>(wrong_type), std::invalid_argument);
  }
  EXPECT_FALSE(owner.expired());
  EXPECT_EQ(*retained.begin(), 8);
  retained = {};
  EXPECT_TRUE(owner.expired());

  pr::uncasted_gdal_raster_view<std::int16_t> empty;
  EXPECT_THROW(pr::buffer_raster<std::int16_t>(empty), std::invalid_argument);
}

TEST(RasterTest, WritableBufferedRasterHandlesGdalSources) {
  using writable_view = pr::buffered_raster_view<int, pr::access::read_write>;
  using readonly_source = pr::uncasted_gdal_raster_view<int,
    pr::iteration_type::multi_pass, pr::access::read_only>;
  using casting_source = pr::gdal_raster_view<int>;
  using computed_source = decltype(pr::uniform(1, 1, 0));
  static_assert(std::constructible_from<writable_view, pr::uncasted_gdal_raster_view<int>>);
  static_assert(!std::constructible_from<writable_view, readonly_source>);
  static_assert(!std::constructible_from<writable_view, casting_source>);
  static_assert(!std::constructible_from<writable_view, computed_source>);
  static_assert(std::ranges::output_range<writable_view, int>);
  static_assert(!std::ranges::output_range<pr::buffered_raster_view<int>, int>);

  const auto path = pr::detail::get_temp_tiff_path();
  std::vector<int> values(260 * 260);
  for (int i = 0; i < static_cast<int>(values.size()); ++i) values[i] = i;
  {
    auto source = pr::create<int>(path, 260, 260);
    ASSERT_EQ(source.get_band()->RasterIO(GF_Write, 0, 0, 260, 260, values.data(),
      260, 260, GDT_Int32, 0, 0, nullptr), CE_None);
    auto buffered = pr::buffer_raster<int, pr::access::read_write>(
      source.sub_raster(1, 1, 258, 258));
    EXPECT_EQ(buffered.get_band().get(), source.get_band().get());
    {
      auto cell = buffered.sub_raster(0, 0, 1, 1);
      *cell.begin() = 42;
      auto nested = buffered.sub_raster(127, 127, 1, 1);
      *nested.begin() = 73;
      auto edge = buffered.sub_raster(257, 257, 1, 1);
      *edge.begin() = 91;
    }
    pr::uncasted_gdal_raster_view<int, pr::iteration_type::single_pass,
      pr::access::read_write> single_pass(source.get_band());
    auto another = pr::buffer_raster<int, pr::access::read_write>(single_pass);
    {
      auto cell = another.sub_raster(2, 3, 1, 1);
      *cell.begin() = 34;
    }
    ASSERT_EQ(buffered.flush(), CE_None);

    pr::uncasted_gdal_raster_view<std::uint32_t> wrong_type(source.get_band());
    EXPECT_THROW((pr::buffer_raster<std::uint32_t, pr::access::read_write>(wrong_type)),
      std::invalid_argument);
    EXPECT_THROW((pr::buffered_raster_view{wrong_type, pr::read_write, pr::single_pass}),
      std::invalid_argument);
  }
  {
    auto reopened = std::shared_ptr<GDALDataset>(
      static_cast<GDALDataset*>(GDALOpen(path.string().c_str(), GA_ReadOnly)), GDALClose);
    ASSERT_NE(reopened, nullptr);
    ASSERT_EQ(reopened->GetRasterBand(1)->RasterIO(GF_Read, 0, 0, 260, 260, values.data(),
      260, 260, GDT_Int32, 0, 0, nullptr), CE_None);
    EXPECT_EQ(values[261], 42);
    EXPECT_EQ(values[128 * 260 + 128], 73);
    EXPECT_EQ(values[258 * 260 + 258], 91);
    EXPECT_EQ(values[2 * 260 + 3], 34);
    EXPECT_EQ(values[0], 0);
    EXPECT_EQ(values[259 * 260 + 259], 259 * 260 + 259);
  }
  EXPECT_TRUE(std::filesystem::remove(path));

  pr::uncasted_gdal_raster_view<int> empty;
  EXPECT_THROW((pr::buffer_raster<int, pr::access::read_write>(empty)),
    std::invalid_argument);
  writable_view empty_buffered;
  EXPECT_THROW(empty_buffered.flush(), pr::gdal_raster_view_works_on_unitialized_band);

  auto retained = [] {
    auto temporary = pr::create_temp_uncasted<int>(1, 1);
    return pr::buffer_raster<int, pr::access::read_write>(temporary);
  }();
  { *retained.begin() = 17; }
  ASSERT_EQ(retained.flush(), CE_None);
  EXPECT_EQ(static_cast<int>(*retained.begin()), 17);
}

TEST(RasterTest, BufferedRasterConstructorSelectsIteratorAndAccess) {
  auto owner = pr::create_temp_uncasted<int>(130, 130);
  pr::uncasted_gdal_raster_view<int> source(owner.get_band());
  auto default_view = pr::buffered_raster_view{source};
  auto readonly_default = pr::buffered_raster_view{source, pr::read_only};
  auto readonly_single = pr::buffered_raster_view{source, pr::single_pass};
  auto readonly_explicit = pr::buffered_raster_view{source, pr::read_only, pr::single_pass};
  auto writable_default = pr::buffered_raster_view{source, pr::read_write};
  auto writable_multi = pr::buffered_raster_view{source, pr::read_write, pr::multi_pass};
  auto writable_single = pr::buffered_raster_view{source, pr::read_write, pr::single_pass};
  auto factory_single = pr::buffer_raster<int, pr::access::read_write,
    pr::iteration_type::single_pass>(source);
  using readonly_single_type = pr::buffered_raster_view<int, pr::access::read_only,
    pr::iteration_type::single_pass>;
  using writable_single_type = pr::buffered_raster_view<int, pr::access::read_write,
    pr::iteration_type::single_pass>;
  using readonly_source = pr::uncasted_gdal_raster_view<int,
    pr::iteration_type::multi_pass, pr::access::read_only>;
  using casting_source = pr::gdal_raster_view<int>;
  static_assert(std::same_as<decltype(default_view), pr::buffered_raster_view<int>>);
  static_assert(std::same_as<decltype(readonly_default), pr::buffered_raster_view<int>>);
  static_assert(std::same_as<decltype(readonly_single), readonly_single_type>);
  static_assert(std::same_as<decltype(readonly_explicit), readonly_single_type>);
  static_assert(std::same_as<decltype(writable_default),
    pr::buffered_raster_view<int, pr::access::read_write>>);
  static_assert(std::same_as<decltype(writable_multi), decltype(writable_default)>);
  static_assert(std::same_as<decltype(writable_single), writable_single_type>);
  static_assert(std::same_as<decltype(writable_single.sub_raster(0, 0, 1, 1)),
    writable_single_type>);
  static_assert(std::same_as<decltype(factory_single), writable_single_type>);
  static_assert(decltype(writable_single)::iterator::is_single_pass);
  static_assert(std::ranges::output_range<writable_single_type, int>);
  static_assert(std::ranges::input_range<readonly_single_type>);
  static_assert(!std::ranges::forward_range<readonly_single_type>);
  static_assert(!std::constructible_from<writable_single_type, readonly_source>);
  static_assert(!std::constructible_from<writable_single_type, casting_source>);
  static_assert(!std::constructible_from<writable_single_type, readonly_source,
    decltype(pr::read_write), decltype(pr::single_pass)>);
  EXPECT_EQ(writable_single.get_band().get(), source.get_band().get());

  {
    auto region = writable_single.sub_raster(1, 1, 128, 128);
    auto it = region.begin();
    for (int value = 1; value <= region.size(); ++value, ++it) *it = value;
    EXPECT_EQ(it, region.end());
  }
  ASSERT_EQ(writable_single.flush(), CE_None);
  std::vector<int> values(130 * 130);
  ASSERT_EQ(source.get_band()->RasterIO(GF_Read, 0, 0, 130, 130, values.data(),
    130, 130, GDT_Int32, 0, 0, nullptr), CE_None);
  EXPECT_EQ(values[0], 0);
  EXPECT_EQ(values[131], 1);
  EXPECT_EQ(values[128 * 130 + 128], 128 * 128);
  EXPECT_EQ(values[129 * 130 + 129], 0);

  auto computed = pr::buffered_raster_view{pr::uniform(2, 2, 7),
    pr::read_only, pr::single_pass};
  static_assert(std::same_as<decltype(computed), readonly_single_type>);
  EXPECT_EQ(*computed.begin(), 7);
}

TEST(RasterTest, WritableBufferedRasterChecksBandAccessAndFlushErrors) {
  struct test_band : GDALRasterBand {
    bool fail = true;
    explicit test_band(GDALDataset* dataset) {
      poDS = dataset;
      nBand = 1;
      nRasterXSize = nRasterYSize = 256;
      nBlockXSize = nBlockYSize = 128;
      eDataType = GDT_Int32;
      eAccess = GA_Update;
    }
    void make_readonly() { eAccess = GA_ReadOnly; }
    CPLErr IReadBlock(int, int, void* data) override {
      std::fill_n(static_cast<int*>(data), 128 * 128, 0);
      return CE_None;
    }
    CPLErr IWriteBlock(int, int, void*) override {
      if (fail) {
        CPLError(CE_Failure, CPLE_AppDefined, "test band write failed");
        return CE_Failure;
      }
      return CE_None;
    }
  };
  struct test_dataset : GDALDataset {
    test_dataset() {
      nRasterXSize = nRasterYSize = 256;
      eAccess = GA_Update;
      SetBand(1, new test_band(this));
    }
  };
  struct restore_cache_limit {
    GIntBig original = GDALGetCacheMax64();
    ~restore_cache_limit() { GDALSetCacheMax64(original); }
  } restore_limit;
  GDALSetCacheMax64(32768);
  auto dataset = std::shared_ptr<test_dataset>(new test_dataset, [](test_dataset* ds) {
    GDALClose(ds);
  });
  auto band = std::shared_ptr<GDALRasterBand>(dataset, dataset->GetRasterBand(1));
  pr::uncasted_gdal_raster_view<int> source(band);
  auto buffered = pr::buffer_raster<int, pr::access::read_write>(source);
  CPLPushErrorHandler(CPLQuietErrorHandler);
  CPLErrorReset();
  { *buffered.begin() = 1; }
  {
    auto other = buffered.sub_raster(129, 129, 1, 1);
    *other.begin() = 2;
  }
  EXPECT_NE(std::string(CPLGetLastErrorMsg()).find("test band write failed"),
    std::string::npos);
  static_cast<test_band*>(band.get())->fail = false;
  EXPECT_EQ(buffered.flush(), CE_Failure);
  EXPECT_GE(CPLGetLastErrorType(), CE_Failure);
  CPLPopErrorHandler();
  static_cast<test_band*>(band.get())->make_readonly();
  EXPECT_THROW((pr::buffer_raster<int, pr::access::read_write>(source)),
    std::invalid_argument);
  EXPECT_THROW((pr::buffered_raster_view{source, pr::read_write, pr::single_pass}),
    std::invalid_argument);
}

TEST(RasterTest, BufferedRasterHandlesLargeDimensionsWithoutSizeOverflow) {
  auto raster = pr::buffer_raster<int>(pr::uniform(50000, 50000, 7));
  EXPECT_THROW(raster.size(), std::length_error);
  auto cell = raster.sub_raster(49999, 49999, 1, 1);
  EXPECT_EQ(*cell.begin(), 7);
}

TEST(RasterTest, BufferedRasterPreservesAvailableGdalMetadata) {
  GDALAllRegister();
  auto* driver = GetGDALDriverManager()->GetDriverByName("MEM");
  ASSERT_NE(driver, nullptr);
  std::shared_ptr<GDALDataset> dataset(
    driver->Create("", 5, 4, 1, GDT_Int32, nullptr), GDALClose);
  ASSERT_NE(dataset, nullptr);
  double transform[]{10, 2, 0, 20, 0, -2};
  ASSERT_EQ(dataset->SetGeoTransform(transform), CE_None);
  OGRSpatialReference spatial_ref;
  ASSERT_EQ(spatial_ref.SetLocalCS("buffer test"), OGRERR_NONE);
  ASSERT_EQ(dataset->SetSpatialRef(&spatial_ref), CE_None);
  auto band = std::shared_ptr<GDALRasterBand>(dataset, dataset->GetRasterBand(1));
  ASSERT_EQ(band->SetNoDataValue(-9999), CE_None);
  auto source = pr::make_gdalrasterdata_view<int>(band).sub_raster(1, 2, 2, 3);
  auto buffered = pr::buffer_raster<int>(source);
  double actual[6]{};
  ASSERT_EQ(buffered.get_geo_transform(actual), CE_None);
  EXPECT_DOUBLE_EQ(actual[0], 14);
  EXPECT_DOUBLE_EQ(actual[3], 18);
  ASSERT_TRUE(buffered.get_nodata_value());
  EXPECT_EQ(*buffered.get_nodata_value(), -9999);
  const auto* actual_srs = buffered.get_band()->GetDataset()->GetSpatialRef();
  ASSERT_NE(actual_srs, nullptr);
  EXPECT_TRUE(actual_srs->IsSame(&spatial_ref));
}

TEST(RasterTest, BufferedRasterReportsSourceFailures) {
  auto raster = pr::create_temp<int>(2, 2);
  auto source = pr::transform([](int) -> int {
    throw std::runtime_error("source evaluation failed");
  }, raster);
  auto buffered = pr::buffer_raster<int>(source);
  CPLErrorReset();
  CPLPushErrorHandler(CPLQuietErrorHandler);
  EXPECT_THROW(buffered.begin(), pr::reading_from_raster_failed);
  CPLPopErrorHandler();
  EXPECT_NE(std::string(CPLGetLastErrorMsg()).find("source evaluation failed"),
    std::string::npos);
}

TEST(RasterTest, GdalIteratorDecrementsAcrossRowsAndBlocks) {
  constexpr int rows = 260;
  constexpr int cols = 260;
  auto raster = pr::create_temp<int>(rows, cols);
  ASSERT_LT(raster.get_block_rows(), rows);
  ASSERT_LT(raster.get_block_cols(), cols);
  std::vector<int> values(rows * cols);
  for (int i = 0; i < rows * cols; ++i) values[i] = i;
  ASSERT_EQ(raster.get_band()->RasterIO(
      GF_Write, 0, 0, cols, rows, values.data(), cols, rows,
      GDT_Int32, 0, 0, nullptr), CE_None);

  auto check_reverse = [](const auto& view, int first_row, int first_col) {
    auto begin = view.begin();
    auto iter = view.end();
    for (int index = view.rows() * view.cols(); index > 0;) {
      --iter;
      --index;
      ASSERT_EQ(iter - begin, index) << "index " << index;
      EXPECT_EQ(static_cast<int>(*iter),
          (first_row + index / view.cols()) * cols + first_col + index % view.cols())
          << "index " << index;
      auto next = iter;
      ++next;
      EXPECT_EQ(next - begin, index + 1) << "index " << index;
    }
    EXPECT_EQ(iter, begin);
  };

  check_reverse(raster.sub_raster(0, 0, 3, 2), 0, 0);
  check_reverse(raster.sub_raster(1, 0, 3, cols), 1, 0);
  check_reverse(raster.sub_raster(2, 0, 2, 256), 2, 0);
  check_reverse(raster.sub_raster(2, 1, 2, 255), 2, 1);
  check_reverse(raster.sub_raster(254, 1, 4, 258), 254, 1);
  check_reverse(raster.sub_raster(254, 255, 4, 1), 254, 255);

  auto buffered = pr::buffer_raster<int>(raster);
  check_reverse(buffered.sub_raster(2, 1, 2, 127), 2, 1);
  check_reverse(buffered.sub_raster(126, 127, 4, 130), 126, 127);
  pr::uncasted_gdal_raster_view<int, pr::iteration_type::multi_pass,
    pr::access::read_only> uncasted(raster.get_band());
  auto reused = pr::buffer_raster<int>(uncasted);
  check_reverse(reused.sub_raster(254, 1, 4, 258), 254, 1);
  check_reverse(reused.sub_raster(254, 255, 4, 1), 254, 255);
}

TEST(RasterTest, WeightedWindowWithFloatWeights) {
  GDALAllRegister();
  pr::weighted_window<pr::default_raster_allocator, float> window(
    1.0, [](double distance) { return static_cast<float>(distance + 0.5); });
  static_assert(std::is_same_v<decltype(window.m_kernel),
    pr::buffered_raster_view<float, pr::access::read_write>>);
  auto center = window.m_kernel.begin() + 4;
  EXPECT_FLOAT_EQ(*center, 0.5f);
  EXPECT_FLOAT_EQ(*(center + 1), 1.5f);
}

TEST(RasterTest, CircularInterspersion) {
  GDALAllRegister();
  auto* driver = GetGDALDriverManager()->GetDriverByName("MEM");
  ASSERT_NE(driver, nullptr);
  std::unique_ptr<GDALDataset, decltype(&GDALClose)> dataset(
    driver->Create("", 5, 5, 1, GDT_Int32, nullptr), &GDALClose);
  ASSERT_NE(dataset, nullptr);
  auto raster = pr::make_gdalrasterdata_view<int>(dataset->GetRasterBand(1));
  const std::vector<int> values{
    1, 1, 2, 2, 2,
    1, 1, 2, 2, 2,
    3, 3, 3, 2, 2,
    3, 3, 3, 1, 1,
    3, 3, 3, 1, 1};
  auto source = raster.begin();
  for (int value : values) *source++ = value;
  auto readonly = pr::make_gdalrasterdata_view<
    int, pr::iteration_type::multi_pass, pr::access::read_only>(raster.get_band().get());
  auto result = pr::moving_window_indicator(
    readonly, pr::edge_circle(1), pr::interspersion_generator<int>{std::optional<int>{-9999}});
  auto valid = pr::nodata_to_optional(readonly, -9999);
  auto counts = pr::moving_window_indicator(
    valid, pr::circle(1), pr::count_generator<int, int>{});
  std::vector<std::optional<double>> output;
  auto metric_iter = result.begin();
  auto count_iter = counts.begin();
  for (std::size_t i = 0; i < values.size(); ++i, ++metric_iter, ++count_iter) {
    EXPECT_GT(*count_iter, 0);
    output.push_back(*metric_iter);
  }
  ASSERT_EQ(output.size(), values.size());
  ASSERT_TRUE(output[6].has_value());
  EXPECT_NEAR(*output[6], std::log(2.0) / std::log(3.0), 1e-12);
}

TEST(RasterTest, ShannonCountsDiscardInactiveClasses) {
  pr::shannon_diversity indicator;
  for (int category = 0; category < 10000; ++category) {
    indicator.add_sample(category);
  }
  const auto peak_bucket_count = indicator.cv.counts.bucket_count();
  for (int category = 0; category < 10000; ++category) {
    indicator.subtract_sample(category);
  }
  EXPECT_TRUE(indicator.cv.counts.empty());
  EXPECT_LT(indicator.cv.counts.bucket_count(), peak_bucket_count);

  for (int repeat = 0; repeat < 3; ++repeat) {
    indicator.add_sample(1, 0.1);
  }
  for (int repeat = 0; repeat < 3; ++repeat) {
    indicator.subtract_sample(1, 0.1);
  }
  EXPECT_TRUE(indicator.cv.counts.empty());
}

TEST(RasterTest, GdalBlockSupportsInt64AndRejectsComplexTypes) {
  std::int64_t value = 42;
  pr::block_iterator<double, pr::iteration_type::multi_pass, pr::access::read_only>
      int64_iterator(GDT_Int64, GA_ReadOnly, reinterpret_cast<char*>(&value));
  EXPECT_EQ(*int64_iterator, 42.0);

  char complex_value[sizeof(std::int16_t) * 2]{};
  EXPECT_THROW(
      (pr::block_iterator<double, pr::iteration_type::multi_pass, pr::access::read_only>(
          GDT_CInt16, GA_ReadOnly, complex_value)),
      std::invalid_argument);
}

TEST(RasterTest, PatchLabelingRejectsUnrepresentableSourceSize) {
  EXPECT_THROW(
      pr::validate_patch_labeling_size(std::numeric_limits<int>::max(), 2),
      std::length_error);
  EXPECT_NO_THROW(pr::validate_patch_labeling_size(1024, 1024));
}

TEST(RasterTest, PatchQueueLimitAllowsFullQueueAndKeepsFailure) {
  bool limit_exceeded = false;
  pr::detail::patch_labeling_queue queue(limit_exceeded, 2);
  EXPECT_NO_THROW(queue.push_back({0, 0}));
  EXPECT_NO_THROW(queue.push_back({0, 1}));
  EXPECT_FALSE(limit_exceeded);
  EXPECT_EQ(queue.front(), (std::pair<int, int>{0, 0}));
  queue.pop_front();
  EXPECT_NO_THROW(queue.push_back({1, 0}));
  try {
    queue.push_back({1, 1});
    FAIL() << "expected flood-fill queue limit error";
  } catch (const std::length_error& error) {
    EXPECT_NE(std::string(error.what()).find("queued flood-fill cells"), std::string::npos);
  }
  EXPECT_TRUE(limit_exceeded);
  queue.pop_front();
  EXPECT_THROW(
      queue.push_back({1, 1}),
      std::length_error);
  EXPECT_THROW(
      pr::detail::validate_patch_queue_capacity(0, 1'000'000, limit_exceeded),
      std::length_error);
}

TEST(RasterTest, PatchLabelingEnforcesPatchCountNotCellCount) {
  constexpr int rows = 1000;
  constexpr int cols = 1001;
  auto raster = pr::create_temp<int>(rows, cols);
  std::vector<int> values(rows * cols);
  for (int row = 0; row < rows; ++row) {
    for (int col = 0; col < cols; ++col) {
      values[row * cols + col] = (row + col) % 2;
    }
  }
  ASSERT_EQ(raster.get_band()->RasterIO(
      GF_Write, 0, 0, cols, rows, values.data(), cols, rows,
      GDT_Int32, 0, 0, nullptr), CE_None);

  {
    auto patches = pr::patch_raster(
        raster.sub_raster(0, 0, rows, 1000), pr::rook_contiguity{});
    auto begin = patches.begin();
    ASSERT_TRUE((*begin).has_value());
    EXPECT_EQ((*begin)->m_area, 1);
    auto last = patches.end();
    --last;
    ASSERT_TRUE((*last).has_value());
    EXPECT_EQ((*last)->m_id, 999999);
  }
  for (int row = 0; row < rows; ++row) values[row * cols + cols - 1] = -1;
  ASSERT_EQ(raster.get_band()->RasterIO(
      GF_Write, 0, 0, cols, rows, values.data(), cols, rows,
      GDT_Int32, 0, 0, nullptr), CE_None);
  {
    auto valid = pr::nodata_to_optional(raster, -1);
    auto patches = pr::patch_raster(valid, pr::rook_contiguity{});
    EXPECT_NO_THROW(patches.begin());
    auto last = patches.end();
    --last;
    EXPECT_FALSE((*last).has_value());
    --last;
    ASSERT_TRUE((*last).has_value());
    EXPECT_EQ((*last)->m_id, 999999);
  }
  for (int row = 0; row < rows; ++row) {
    values[row * cols + cols - 1] = (row + cols - 1) % 2;
  }
  ASSERT_EQ(raster.get_band()->RasterIO(
      GF_Write, 0, 0, cols, rows, values.data(), cols, rows,
      GDT_Int32, 0, 0, nullptr), CE_None);
  {
    auto patches = pr::patch_raster(raster, pr::rook_contiguity{});
    for (int attempt = 0; attempt < 2; ++attempt) {
      try {
        patches.begin();
        FAIL() << "expected patch-count limit error";
      } catch (const std::length_error& error) {
        EXPECT_NE(std::string(error.what()).find("1,000,000 patches"), std::string::npos);
      }
    }
  }
  std::fill(values.begin(), values.end(), 1);
  ASSERT_EQ(raster.get_band()->RasterIO(
      GF_Write, 0, 0, cols, rows, values.data(), cols, rows,
      GDT_Int32, 0, 0, nullptr), CE_None);
  auto patches = pr::patch_raster(raster, pr::rook_contiguity{});
  auto begin = patches.begin();
  ASSERT_TRUE((*begin).has_value());
  EXPECT_EQ((*begin)->m_area, rows * cols);
}
