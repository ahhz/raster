#include <pronto/raster/io.h>
#include <gtest/gtest.h>

#include <concepts>
#include <filesystem>
#include <optional>
#include <variant>

namespace pr = pronto::raster;
namespace fs = std::filesystem;

TEST(RasterTest, BufferedIODefaultsAndVariants) {
  using writable = pr::buffered_raster_view<int, pr::access::read_write>;
  using readonly = pr::buffered_raster_view<int, pr::access::read_only,
    pr::iteration_type::single_pass>;
  static_assert(std::copy_constructible<readonly>);
  static_assert(std::ranges::view<readonly>);
  static_assert(!std::constructible_from<writable, readonly>);
  static_assert(std::same_as<decltype(pr::create_temp<int>(5, 3)), writable>);
  static_assert(std::same_as<decltype(pr::create_temp_uncasted<int>(5, 3)), writable>);
  using nodata = pr::nodata_transformed_view<readonly>;
  const auto path = pr::detail::get_temp_tiff_path();
  {
    auto raster = pr::create<int>(path, 5, 3);
    raster.set_nodata_value(true, -99);
    { *raster.begin() = 42; }
    ASSERT_EQ(raster.flush(), CE_None);
    ASSERT_EQ(raster.get_band()->GetDataset()->FlushCache(), CE_None);

    auto view = pr::make_gdalrasterdata_view<int, pr::iteration_type::single_pass,
      pr::access::read_only>(raster.get_band());
    static_assert(std::same_as<decltype(view), readonly>);
    EXPECT_EQ(view.get_band().get(), raster.get_band().get());
    EXPECT_EQ(*view.begin(), 42);
    EXPECT_EQ(view.get_nodata_value(), std::optional<int>{-99});
    auto wrapped = pr::buffered_raster_view{view, pr::single_pass};
    EXPECT_EQ(wrapped.get_band().get(), view.get_band().get());
    auto readonly_region = pr::buffer_raster<int>(raster.sub_raster(1, 1, 3, 2));
    EXPECT_EQ(readonly_region.get_band().get(), raster.get_band().get());
    EXPECT_EQ(readonly_region.get_first_row(), 1);
    EXPECT_EQ(readonly_region.get_first_col(), 1);
    auto assigned = pr::create_temp<int>(5, 3);
    pr::assign_blocked(assigned, view);
    EXPECT_EQ(static_cast<int>(*assigned.begin()), 42);

    auto variant = pr::open_variant_typed<int, pr::iteration_type::single_pass,
      pr::access::read_only>(raster.get_band());
    ASSERT_TRUE(std::holds_alternative<nodata>(variant));
    EXPECT_EQ(*std::get<nodata>(variant).begin(), std::optional<int>{42});
  }
  {
    auto opened = pr::open<int, pr::iteration_type::single_pass, pr::access::read_only>(path);
    static_assert(std::same_as<decltype(opened), readonly>);
    EXPECT_EQ(*opened.begin(), 42);
    auto typed = pr::open_variant_typed<int, pr::iteration_type::single_pass,
      pr::access::read_only>(path);
    static_assert(std::same_as<decltype(typed), readonly>);
    EXPECT_EQ(*typed.begin(), 42);
    auto opened_variant = pr::open_variant<pr::iteration_type::single_pass,
      pr::access::read_only>(path);
    ASSERT_TRUE(std::holds_alternative<nodata>(opened_variant));
    EXPECT_EQ(*std::get<nodata>(opened_variant).begin(), std::optional<int>{42});
  }
  EXPECT_TRUE(fs::remove(path));
}

TEST(RasterTest, BufferedIOConversionAndExplicitCasting) {
  const auto path = pr::detail::get_temp_tiff_path();
  ASSERT_FALSE(fs::exists(path));
  EXPECT_THROW((pr::create<int>(path, 4, 4, GDT_Byte)), std::invalid_argument);
  EXPECT_FALSE(fs::exists(path));
  EXPECT_THROW((pr::create_temp<int>(4, 4, GDT_Byte)), std::invalid_argument);
  {
    auto legacy = pr::create_casting<int>(path, 4, 4, GDT_Byte);
    static_assert(std::same_as<decltype(legacy), pr::gdal_raster_view<int>>);
    { *legacy.begin() = 123; }
  }
  EXPECT_THROW((pr::open<int>(path)), std::invalid_argument);
  {
    auto converted = pr::open<int, pr::iteration_type::single_pass, pr::access::read_only>(path);
    static_assert(std::same_as<decltype(converted), pr::buffered_raster_view<int,
      pr::access::read_only, pr::iteration_type::single_pass>>);
    EXPECT_EQ(*converted.begin(), 123);
    EXPECT_EQ(converted.get_band()->GetRasterDataType(), GDT_Int32);
  }
  {
    auto legacy = pr::open_casting<int>(path);
    { *legacy.begin() = 77; }
  }
  {
    auto legacy = pr::open_casting<int, pr::iteration_type::multi_pass,
      pr::access::read_only>(path);
    EXPECT_EQ(*legacy.begin(), 77);
    EXPECT_THROW((pr::make_gdalrasterdata_view<int>(legacy.get_band())), std::invalid_argument);
    auto explicit_cast = pr::make_casting_gdalrasterdata_view<int>(legacy.get_band());
    EXPECT_EQ(*explicit_cast.begin(), 77);
  }
  EXPECT_TRUE(fs::remove(path));
}

TEST(RasterTest, BufferedIOModelCreation) {
  auto model = pr::create_temp<int>(3, 4);
  auto temporary = pr::create_temp_from_model<float>(model);
  static_assert(std::same_as<decltype(temporary),
    pr::buffered_raster_view<float, pr::access::read_write>>);
  EXPECT_EQ(temporary.rows(), 3);
  EXPECT_EQ(temporary.cols(), 4);
  EXPECT_THROW((pr::create_temp_from_model<int>(model, GDT_Byte)), std::invalid_argument);
  auto legacy = pr::create_temp_from_model_casting<int>(model, GDT_Byte);
  { *legacy.begin() = 18; }
  EXPECT_EQ(static_cast<int>(*legacy.begin()), 18);

  for (bool compressed : {false, true}) {
    const auto path = pr::detail::get_temp_tiff_path();
    if (compressed) {
      EXPECT_THROW((pr::create_compressed_from_model<int>(path, model, GDT_Byte)),
        std::invalid_argument);
    } else {
      EXPECT_THROW((pr::create_from_model<int>(path, model, GDT_Byte)),
        std::invalid_argument);
    }
    EXPECT_FALSE(fs::exists(path));
    {
      auto output = compressed ? pr::create_compressed_from_model<float>(path, model)
                               : pr::create_from_model<float>(path, model);
      static_assert(std::same_as<decltype(output),
        pr::buffered_raster_view<float, pr::access::read_write>>);
      { *output.begin() = 1.5f; }
      ASSERT_EQ(output.flush(), CE_None);
    }
    EXPECT_TRUE(fs::remove(path));
  }
}
