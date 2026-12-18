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

#include <pronto/raster/io.h>
#include <pronto/raster/padded_raster_view.h>
#include <pronto/raster/raster.h>
namespace pr = pronto::raster;

bool test_padded_raster()
{
  int rows = 3;
  int cols = 2;
  auto a = pr::create_temp<int>(rows, cols);
  for (int i = 0; auto && v : a)
  {
    v = ++i;
  }
  auto leading_rows = 1;
  auto trailing_rows = 2;
  auto leading_cols = 3;
  auto trailing_cols = 4;
  auto pad_value = 0;

  auto pa = pr::pad(a, leading_rows, trailing_rows, leading_cols, trailing_cols, pad_value);
 
  static_assert(pr::RasterConcept<decltype(a)>);
  static_assert(pr::RasterConcept<decltype(pa)>);
  static_assert(std::ranges::random_access_range<decltype(pa)>);
  std::vector<int> vec;
  for (auto && v : pa)
  {
    vec.push_back(v);  
  }
  auto vec2 = std::vector<int>{
    0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 1, 2, 0, 0, 0, 0,
    0, 0, 0, 3, 4, 0, 0, 0, 0,
    0, 0, 0, 5, 6, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0 };
  
  return vec == vec2;;
}

bool test_padded_raster_trailing_cols()
{
  int rows = 3;
  int cols = 2;
  auto a = pr::create_temp<int>(rows, cols);
  for (int i = 0; auto && v : a)
  {
    v = ++i;
  }
  auto leading_rows = 0;
  auto trailing_rows = 0;
  auto leading_cols = 0;
  auto trailing_cols = 2;
  auto pad_value = 0;

  auto pa = pr::pad(a, leading_rows, trailing_rows, leading_cols, trailing_cols, pad_value);

  static_assert(pr::RasterConcept<decltype(a)>);
  static_assert(pr::RasterConcept<decltype(pa)>);

  std::vector<int> vec;
  for (auto&& v : pa)
  {
    vec.push_back(v);
  }
  auto vec2 = std::vector<int>{ 
    1,2,0,0,
    3,4,0,0,
    5,6,0,0};

  return vec == vec2;;
}

bool test_padded_raster_leading_cols()
{
  int rows = 3;
  int cols = 2;
  auto a = pr::create_temp<int>(rows, cols);
  for (int i = 0; auto && v : a)
  {
    v = ++i;
  }
  auto leading_rows = 0;
  auto trailing_rows = 0;
  auto leading_cols = 2;
  auto trailing_cols = 0;
  auto pad_value = 0;

  auto pa = pr::pad(a, leading_rows, trailing_rows, leading_cols, trailing_cols, pad_value);

  static_assert(pr::RasterConcept<decltype(a)>);
  static_assert(pr::RasterConcept<decltype(pa)>);

  std::vector<int> vec;
  for (auto&& v : pa)
  {
    vec.push_back(v);
  }
  auto vec2 = std::vector<int>{
    0,0,1,2,
    0,0,3,4,
    0,0,5,6 };

  return vec == vec2;;
}
bool test_padded_raster_trailing_rows()
{
  int rows = 3;
  int cols = 2;
  auto a = pr::create_temp<int>(rows, cols);
  for (int i = 0; auto && v : a)
  {
    v = ++i;
  }
  auto leading_rows = 0;
  auto trailing_rows = 2;
  auto leading_cols = 0;
  auto trailing_cols = 0;
  auto pad_value = 0;

  auto pa = pr::pad(a, leading_rows, trailing_rows, leading_cols, trailing_cols, pad_value);

  static_assert(pr::RasterConcept<decltype(a)>);
  static_assert(pr::RasterConcept<decltype(pa)>);

  std::vector<int> vec;
  for (auto&& v : pa)
  {
    vec.push_back(v);
  }
  auto vec2 = std::vector<int>{
    1,2,
    3,4,
    5,6,
    0,0,
    0,0 };

  return vec == vec2;;
}

bool test_padded_raster_leading_rows()
{
  int rows = 3;
  int cols = 2;
  auto a = pr::create_temp<int>(rows, cols);
  for (int i = 0; auto && v : a)
  {
    v = ++i;
  }
  auto leading_rows = 2;
  auto trailing_rows = 0;
  auto leading_cols = 0;
  auto trailing_cols = 0;
  auto pad_value = 0;

  auto pa = pr::pad(a, leading_rows, trailing_rows, leading_cols, trailing_cols, pad_value);

  static_assert(pr::RasterConcept<decltype(a)>);
  static_assert(pr::RasterConcept<decltype(pa)>);

  std::vector<int> vec;
  for (auto&& v : pa)
  {
    vec.push_back(v);
  }
  auto vec2 = std::vector<int>{
    0,0,
    0,0,
    1,2,
    3,4,
    5,6 };

  return vec == vec2;;
}
TEST(RasterTest, PaddedRaster) {
  EXPECT_TRUE(test_padded_raster());
  EXPECT_TRUE(test_padded_raster_leading_rows());
  EXPECT_TRUE(test_padded_raster_leading_cols());
  EXPECT_TRUE(test_padded_raster_trailing_rows());
  EXPECT_TRUE(test_padded_raster_trailing_cols());
}

TEST(RasterTest, PaddedSubRasterInsidePadding) {
  auto raster = pr::create_temp<int>(3, 2);
  for (int value = 0; auto&& cell : raster) cell = ++value;
  auto padded = pr::pad(raster, 3, 4, 3, 4, -1);

  for (const auto& [row, col] : std::vector<std::pair<int, int>>{
         {0, 0}, {0, 4}, {4, 0}, {7, 4}, {4, 7}}) {
    auto sub = padded.sub_raster(row, col, 1, 1);
    ASSERT_EQ(sub.rows(), 1);
    ASSERT_EQ(sub.cols(), 1);
    std::vector<int> values;
    for (auto value : sub) values.push_back(value);
    EXPECT_EQ(values, std::vector<int>{-1});
  }

  auto padding_column = padded.sub_raster(3, 0, 3, 1);
  std::vector<int> values;
  for (auto value : padding_column) values.push_back(value);
  EXPECT_EQ(values, (std::vector<int>{-1, -1, -1}));

  for (int row = 0; row + 2 <= padded.rows(); ++row) {
    for (int col = 0; col + 2 <= padded.cols(); ++col) {
      auto sub = padded.sub_raster(row, col, 2, 2);
      ASSERT_EQ(sub.rows(), 2);
      ASSERT_EQ(sub.cols(), 2);
      std::vector<int> actual;
      for (auto value : sub) actual.push_back(value);
      std::vector<int> expected;
      for (int r = row; r < row + 2; ++r) {
        for (int c = col; c < col + 2; ++c) {
          expected.push_back(r >= 3 && r < 6 && c >= 3 && c < 5
            ? (r - 3) * 2 + (c - 3) + 1 : -1);
        }
      }
      EXPECT_EQ(actual, expected) << "row " << row << ", column " << col;
    }
  }
}
