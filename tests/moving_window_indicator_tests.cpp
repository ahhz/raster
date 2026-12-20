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
#include <gtest/gtest.h>

#include <algorithm>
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

namespace pr = pronto::raster;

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
}

TEST(RasterTest, WeightedWindowWithFloatWeights) {
  GDALAllRegister();
  pr::weighted_window<pr::default_raster_allocator, float> window(
    1.0, [](double distance) { return static_cast<float>(distance + 0.5); });
  static_assert(std::is_same_v<decltype(window.m_kernel), pr::gdal_raster_view<float>>);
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
