//
//=======================================================================
// Copyright 2015-2022
// Author: Alex Hagen-Zanker
// University of Surrey
//
// Distributed under the MIT Licence (http://opensource.org/licenses/MIT)
//=======================================================================

// TODO: When a GDALRasterBand is closed, now its parent GDALDataSet is
// closed. This will be problematic when multiple bands from the same
// dataset are used.  So for now we only support one band per
// dataset.

#pragma once
#include <pronto/raster/assign.h>
#include <pronto/raster/buffered_raster_view.h>
#include <pronto/raster/exceptions.h>
#include <pronto/raster/gdal_data_type.h>
#include <pronto/raster/gdal_includes.h>
#include <pronto/raster/gdal_raster_view.h>
#include <pronto/raster/uncasted_gdal_raster_view.h>
#include <pronto/raster/optional.h>

#include <filesystem>
#include <iostream>

namespace pronto
{
  namespace raster
  {
    enum class is_temporary
    {
      no,
      yes
    };

    namespace detail {
      GDALDataset* create_compressed_gdaldataset(
          const std::filesystem::path& path, int rows, int cols
          , GDALDataType datatype, int nBands = 1);
      
      GDALDataset* create_standard_gdaldataset(
          const std::filesystem::path& path, int rows, int cols
          , GDALDataType datatype, int nBands = 1);
      
      GDALDataset* create_compressed_gdaldataset_from_model
      (const std::filesystem::path& path
          , const gdal_raster_view_base& model
          , GDALDataType datatype, int nBands = 1);
      
      GDALDataset* create_standard_gdaldataset_from_model
      (const std::filesystem::path& path
          , const gdal_raster_view_base& model
          , GDALDataType datatype, int nBands = 1);

      std::filesystem::path get_temp_tiff_path();
      void optionally_update_statistics(GDALRasterBand* band);

      // --- Deleter for GDALRasterBand that manages its parent GDALDataset ---
      struct gdal_band_and_dataset_deleter {
        // Constructor to capture the dataset and whether to delete files
        gdal_band_and_dataset_deleter(GDALDataset* dataset, bool delete_files);
        void operator()(GDALRasterBand* band) const;
        GDALDataset* m_dataset = nullptr;
        bool m_delete_files = false;

      };

      std::shared_ptr<GDALDataset> open_dataset(
          const std::filesystem::path& path, access access);

      std::shared_ptr<GDALRasterBand> open_band(std::shared_ptr<GDALDataset> dataset, int band = 1);
      std::shared_ptr<GDALRasterBand> create_band(
          const std::filesystem::path& path, int rows, int cols,
          GDALDataType datatype, is_temporary is_temp);
      std::shared_ptr<GDALRasterBand> create_band_from_model(
          const std::filesystem::path& path
          , const gdal_raster_view_base& model,
          GDALDataType datatype, is_temporary is_temp);
      std::shared_ptr<GDALRasterBand> create_compressed_band_from_model(
          const std::filesystem::path& path
          , const gdal_raster_view_base& model,
          GDALDataType datatype, is_temporary is_temp);
    } // detail
    template<class T, iteration_type IterationType = iteration_type::multi_pass, access AccessType = access::read_write>
    gdal_raster_view<T, IterationType, AccessType> open_casting(const std::filesystem::path& path,int band_index = 1)
    {
      auto dataset = detail::open_dataset(path, AccessType);
      auto band = detail::open_band(dataset, band_index);
      return gdal_raster_view<T, IterationType, AccessType>(band);
    }

    template<class T, iteration_type IterationType = iteration_type::multi_pass>
    auto create_casting(const std::filesystem::path& path, int rows, int cols, GDALDataType data_type = gdal_data_type<T>)
    {
      if (data_type == GDT_Unknown)
      {
        throw(creating_a_raster_failed{});
      }

      std::shared_ptr<GDALRasterBand> band = detail::create_band
        (path, rows, cols, data_type, is_temporary::no);

      return gdal_raster_view<T, IterationType, access::read_write>(band);
    }

    
    template<class T, iteration_type IterationType = iteration_type::multi_pass>
    auto create_temp_casting(int rows, int cols, GDALDataType data_type = gdal_data_type<T>)
    {
      if (data_type == GDT_Unknown) {
        throw(creating_a_raster_failed{});
      }

      auto path = detail::get_temp_tiff_path();

      std::shared_ptr<GDALRasterBand> band = detail::create_band
        (path, rows, cols, data_type, is_temporary::yes);

      return gdal_raster_view<T, IterationType, access::read_write>(band);
    }

    template<class T, iteration_type IterationType = iteration_type::multi_pass>
    auto create_from_model_casting
      ( const std::filesystem::path& path
      , const gdal_raster_view_base& model
      , GDALDataType data_type = gdal_data_type<T>)
    {
      if (data_type == GDT_Unknown) {
        throw(creating_a_raster_failed{});
      }

      auto band = detail::create_band_from_model(path, model, data_type
        , is_temporary::no);

      return gdal_raster_view<T, IterationType, access::read_write>(band);
    }

    template<class T, iteration_type IterationType = iteration_type::multi_pass>
    auto create_compressed_from_model_casting
    (const std::filesystem::path& path
      , const gdal_raster_view_base& model
      , GDALDataType data_type = gdal_data_type<T>)
    {
      if (data_type == GDT_Unknown) {
        throw(creating_a_raster_failed{});
      }

      auto band = detail::create_compressed_band_from_model(path, model
        , data_type, is_temporary::no);

      return gdal_raster_view<T, IterationType, access::read_write>(band);
    }

    template<class T, iteration_type IterationType = iteration_type::multi_pass>
    auto create_temp_from_model_casting(
      const gdal_raster_view_base& model
      , GDALDataType data_type = gdal_data_type<T>)
    {
      if (data_type == GDT_Unknown) {
        throw(creating_a_raster_failed{});
      }

      auto path = detail::get_temp_tiff_path();

      auto band = detail::create_band_from_model(path, model, data_type
        , is_temporary::yes);

      return gdal_raster_view<T, IterationType, access::read_write>(band);
    }

    template<class T, iteration_type IterationType = iteration_type::multi_pass, access AccessType = access::read_write>
    auto make_casting_gdalrasterdata_view(std::shared_ptr<GDALRasterBand> band, GDALDataType data_type = gdal_data_type<T>)
    {
      if (data_type == GDT_Unknown) {
        throw(creating_a_raster_failed{});
      }

      return gdal_raster_view<T,IterationType, AccessType>(band);
    }

    template<class T, iteration_type IterationType = iteration_type::multi_pass, access AccessType = access::read_write>
    auto make_casting_gdalrasterdata_view(
      GDALRasterBand* band
      , GDALDataType data_type =gdal_data_type<T>)
    {
      std::shared_ptr<GDALRasterBand> sh_band(band, [](GDALRasterBand*) {});
      return make_casting_gdalrasterdata_view<T, IterationType, AccessType>(sh_band, data_type);
    }

    namespace detail {
      template<buffered_pixel_type T>
      void require_native_output_type(GDALDataType data_type)
      {
        if (data_type != gdal_data_type<T>) {
          throw std::invalid_argument(
            "writable buffered raster requires a matching GDAL data type; use casting I/O for conversion");
        }
      }

      template<buffered_pixel_type T, iteration_type I, access A>
      buffered_raster_view<T, A, I> buffer_band(std::shared_ptr<GDALRasterBand> band)
      {
        if (!band) throw(gdal_raster_view_works_on_unitialized_band{});
        if (band->GetRasterDataType() == gdal_data_type<T>) {
          return buffered_raster_view<T, A, I>(
            uncasted_gdal_raster_view<T, I, A>(std::move(band)));
        }
        if constexpr (A == access::read_only) {
          return buffered_raster_view<T, A, I>(
            gdal_raster_view<T, I, A>(std::move(band)));
        } else {
          throw std::invalid_argument(
            "writable buffered raster requires a matching GDAL data type; use casting I/O for conversion");
        }
      }
    }

    template<detail::buffered_pixel_type T, iteration_type I = iteration_type::multi_pass,
      access A = access::read_write>
    auto open(const std::filesystem::path& path, int band_index = 1)
    {
      auto dataset = detail::open_dataset(path, A);
      return detail::buffer_band<T, I, A>(detail::open_band(dataset, band_index));
    }

    template<detail::buffered_pixel_type T, iteration_type I = iteration_type::multi_pass>
    auto create(const std::filesystem::path& path, int rows, int cols,
      GDALDataType data_type = gdal_data_type<T>)
    {
      detail::require_native_output_type<T>(data_type);
      return detail::buffer_band<T, I, access::read_write>(
        detail::create_band(path, rows, cols, data_type, is_temporary::no));
    }

    template<detail::buffered_pixel_type T, iteration_type I = iteration_type::multi_pass>
    auto create_temp(int rows, int cols, GDALDataType data_type = gdal_data_type<T>)
    {
      detail::require_native_output_type<T>(data_type);
      return detail::buffer_band<T, I, access::read_write>(
        detail::create_band(detail::get_temp_tiff_path(), rows, cols, data_type, is_temporary::yes));
    }

    template<detail::buffered_pixel_type T, iteration_type I = iteration_type::multi_pass>
    auto create_temp_uncasted(int rows, int cols)
    {
      return create_temp<T, I>(rows, cols);
    }

    template<detail::buffered_pixel_type T, iteration_type I = iteration_type::multi_pass>
    auto create_from_model(const std::filesystem::path& path, const gdal_raster_view_base& model,
      GDALDataType data_type = gdal_data_type<T>)
    {
      detail::require_native_output_type<T>(data_type);
      return detail::buffer_band<T, I, access::read_write>(
        detail::create_band_from_model(path, model, data_type, is_temporary::no));
    }

    template<detail::buffered_pixel_type T, iteration_type I = iteration_type::multi_pass>
    auto create_compressed_from_model(const std::filesystem::path& path,
      const gdal_raster_view_base& model, GDALDataType data_type = gdal_data_type<T>)
    {
      detail::require_native_output_type<T>(data_type);
      return detail::buffer_band<T, I, access::read_write>(
        detail::create_compressed_band_from_model(path, model, data_type, is_temporary::no));
    }

    template<detail::buffered_pixel_type T, iteration_type I = iteration_type::multi_pass>
    auto create_temp_from_model(const gdal_raster_view_base& model,
      GDALDataType data_type = gdal_data_type<T>)
    {
      detail::require_native_output_type<T>(data_type);
      return detail::buffer_band<T, I, access::read_write>(
        detail::create_band_from_model(detail::get_temp_tiff_path(), model, data_type, is_temporary::yes));
    }

    template<detail::buffered_pixel_type T, iteration_type I = iteration_type::multi_pass,
      access A = access::read_write>
    auto make_gdalrasterdata_view(std::shared_ptr<GDALRasterBand> band,
      GDALDataType data_type = gdal_data_type<T>)
    {
      if (data_type == GDT_Unknown) throw(creating_a_raster_failed{});
      return detail::buffer_band<T, I, A>(std::move(band));
    }

    template<detail::buffered_pixel_type T, iteration_type I = iteration_type::multi_pass,
      access A = access::read_write>
    auto make_gdalrasterdata_view(GDALRasterBand* band, GDALDataType data_type = gdal_data_type<T>)
    {
      return make_gdalrasterdata_view<T, I, A>(
        std::shared_ptr<GDALRasterBand>(band, [](GDALRasterBand*) {}), data_type);
    }

    template<iteration_type I = iteration_type::multi_pass, access A = access::read_write>
    struct buffered_raster_variant_helper
    {
      template<class T> using plain_type = buffered_raster_view<T, A, I>;
      template<class T> using nodata_type = nodata_transformed_view<plain_type<T>>;
      using type = std::variant<
        plain_type<std::uint8_t>, plain_type<std::int16_t>, plain_type<std::uint16_t>,
        plain_type<std::int32_t>, plain_type<std::uint32_t>, plain_type<float>, plain_type<double>,
        nodata_type<std::uint8_t>, nodata_type<std::int16_t>, nodata_type<std::uint16_t>,
        nodata_type<std::int32_t>, nodata_type<std::uint32_t>, nodata_type<float>, nodata_type<double>>;
    };

    template<iteration_type I = iteration_type::multi_pass, access A = access::read_write>
    using buffered_raster_variant = typename buffered_raster_variant_helper<I, A>::type;

    template<class T, iteration_type I = iteration_type::multi_pass, access A = access::read_write>
    buffered_raster_variant<I, A> open_variant_typed(std::shared_ptr<GDALRasterBand> band)
    {
      auto raster = detail::buffer_band<T, I, A>(std::move(band));
      auto nodata_value = raster.get_nodata_value();
      if (nodata_value) {
        return buffered_raster_variant<I, A>{nodata_to_optional(raster, *nodata_value)};
      }
      else {
        return buffered_raster_variant<I, A>{raster};
      }
    }


    template<class T, iteration_type I = iteration_type::multi_pass, access A = access::read_write>
    auto open_variant_typed(const std::filesystem::path& path,
      int band_index = 1)
    {
      auto dataset = detail::open_dataset(path, A);
      auto band = detail::open_band(dataset, band_index);
      return detail::buffer_band<T, I, A>(std::move(band));
    }

    template<iteration_type IterationType = iteration_type::multi_pass, access AccessType = access::read_write>
    buffered_raster_variant<IterationType, AccessType> open_variant(const std::filesystem::path& path,
      int band_index = 1)
    {
      auto dataset = detail::open_dataset(path, AccessType);
      auto band = detail::open_band(dataset, band_index);
      switch (band->GetRasterDataType())
      {
      case GDT_Byte:     return open_variant_typed<uint8_t, IterationType, AccessType>(band);
      case GDT_Int16:    return open_variant_typed<int16_t, IterationType, AccessType>(band);
      case GDT_UInt16:   return open_variant_typed<uint16_t, IterationType, AccessType>(band);
      case GDT_Int32:    return open_variant_typed<int32_t, IterationType, AccessType>(band);
      case GDT_UInt32:   return open_variant_typed<uint32_t, IterationType, AccessType>(band);
      case GDT_Float32:  return open_variant_typed<float, IterationType, AccessType>(band);
      case GDT_Float64:  return open_variant_typed<double, IterationType, AccessType>(band);
        // Complex values are now not supported
        //
          //case GDT_CInt16:   return 
          //case GDT_CInt32:   return 
          //case GDT_CFloat32: return
          //case GDT_CFloat64: return 
      }
      throw std::invalid_argument("could not open raster of unknown or complex type");
    }
  }
}
