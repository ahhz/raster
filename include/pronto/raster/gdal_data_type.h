#pragma once

#include <pronto/raster/gdal_includes.h>

#include <cstdint>

namespace pronto {
  namespace raster {
    namespace detail {
      template<class T> struct native_gdal_data_type {
        static constexpr GDALDataType value = GDT_Unknown;
      };
      template<> struct native_gdal_data_type<std::int32_t> {
        static constexpr GDALDataType value = GDT_Int32;
      };
      template<> struct native_gdal_data_type<std::uint32_t> {
        static constexpr GDALDataType value = GDT_UInt32;
      };
      template<> struct native_gdal_data_type<std::int16_t> {
        static constexpr GDALDataType value = GDT_Int16;
      };
      template<> struct native_gdal_data_type<std::uint16_t> {
        static constexpr GDALDataType value = GDT_UInt16;
      };
      template<> struct native_gdal_data_type<std::uint8_t> {
        static constexpr GDALDataType value = GDT_Byte;
      };
      template<> struct native_gdal_data_type<bool> {
        static constexpr GDALDataType value = GDT_Byte;
      };
      template<> struct native_gdal_data_type<float> {
        static constexpr GDALDataType value = GDT_Float32;
      };
      template<> struct native_gdal_data_type<double> {
        static constexpr GDALDataType value = GDT_Float64;
      };
    }

    template<class T>
    inline constexpr GDALDataType gdal_data_type = detail::native_gdal_data_type<T>::value;
  }
}
