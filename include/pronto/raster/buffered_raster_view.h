//=======================================================================
// Copyright 2022
// Author: Alex Hagen-Zanker
// University of Surrey
//
// Distributed under the MIT Licence (http://opensource.org/licenses/MIT)
//=======================================================================

#pragma once

#include <pronto/raster/gdal_raster_view.h>
#include <pronto/raster/gdal_data_type.h>
#include <pronto/raster/raster.h>
#include <pronto/raster/traits.h>
#include <pronto/raster/uncasted_gdal_raster_view.h>

#include <algorithm>
#include <array>
#include <concepts>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace pronto {
  namespace raster {
    namespace detail {
      template<class T>
      concept buffered_pixel_type =
        std::same_as<T, std::uint8_t> ||
        std::same_as<T, std::int16_t> ||
        std::same_as<T, std::uint16_t> ||
        std::same_as<T, std::int32_t> ||
        std::same_as<T, std::uint32_t> ||
        std::same_as<T, float> ||
        std::same_as<T, double>;

      template<class Raster, class T>
      concept buffered_source =
        RasterConcept<Raster> && buffered_pixel_type<T> &&
        std::same_as<typename traits<Raster>::value_type, T> &&
        requires(const Raster& raster) {
          raster.sub_raster(0, 0, 1, 1).begin();
        };

      template<buffered_pixel_type T, class Raster>
      class buffered_raster_band : public GDALRasterBand
      {
      public:
        buffered_raster_band(GDALDataset* dataset, Raster raster,
          std::optional<T> nodata)
          : m_raster(std::move(raster)), m_nodata(nodata)
        {
          poDS = dataset;
          nBand = 1;
          nRasterXSize = m_raster.cols();
          nRasterYSize = m_raster.rows();
          eDataType = gdal_data_type<T>;
          eAccess = GA_ReadOnly;
          nBlockXSize = std::min(128, nRasterXSize);
          nBlockYSize = std::min(128, nRasterYSize);
        }

        double GetNoDataValue(int* success = nullptr) override
        {
          if (success) *success = m_nodata.has_value();
          return m_nodata ? static_cast<double>(*m_nodata) : 0.0;
        }

      protected:
        CPLErr IReadBlock(int block_x, int block_y, void* data) override
        {
          try {
            const int first_col = block_x * nBlockXSize;
            const int first_row = block_y * nBlockYSize;
            const int cols = std::min(nBlockXSize, nRasterXSize - first_col);
            const int rows = std::min(nBlockYSize, nRasterYSize - first_row);
            auto* output = static_cast<T*>(data);
            std::fill_n(output, static_cast<std::size_t>(nBlockXSize) *
              nBlockYSize, T{});
            auto region = m_raster.sub_raster(first_row, first_col, rows, cols);
            auto source = region.begin();
            for (int row = 0; row < rows; ++row) {
              for (int col = 0; col < cols; ++col) {
                output[static_cast<std::size_t>(row) * nBlockXSize + col] = *source;
                if (row + 1 < rows || col + 1 < cols) ++source;
              }
            }
            return CE_None;
          } catch (const std::exception& error) {
            CPLError(CE_Failure, CPLE_AppDefined,
              "Could not evaluate buffered raster block: %s", error.what());
            return CE_Failure;
          } catch (...) {
            CPLError(CE_Failure, CPLE_AppDefined,
              "Could not evaluate buffered raster block: unknown exception");
            return CE_Failure;
          }
        }

      protected:
        Raster m_raster;

      private:
        std::optional<T> m_nodata;
      };

      template<buffered_pixel_type T, iteration_type SourceIteration, access SourceAccess>
      class buffered_gdal_raster_band
        : public buffered_raster_band<T, gdal_raster_view<T, SourceIteration, SourceAccess>>
      {
        using source_type = gdal_raster_view<T, SourceIteration, SourceAccess>;
        using base = buffered_raster_band<T, source_type>;

      public:
        buffered_gdal_raster_band(GDALDataset* dataset, source_type raster,
          std::optional<T> nodata)
          : base(dataset, std::move(raster), nodata)
        {
          this->m_raster.get_band()->GetBlockSize(&m_native_cols, &m_native_rows);
          this->nBlockXSize = std::min(m_native_cols, this->nRasterXSize);
          this->nBlockYSize = std::min(m_native_rows, this->nRasterYSize);
        }

      protected:
        CPLErr IReadBlock(int block_x, int block_y, void* data) override
        {
          try {
            switch (this->m_raster.get_band()->GetRasterDataType()) {
              case GDT_Byte: return read_block<std::uint8_t>(block_x, block_y, data);
              case GDT_Int16: return read_block<std::int16_t>(block_x, block_y, data);
              case GDT_UInt16: return read_block<std::uint16_t>(block_x, block_y, data);
              case GDT_Int32: return read_block<std::int32_t>(block_x, block_y, data);
              case GDT_UInt32: return read_block<std::uint32_t>(block_x, block_y, data);
              case GDT_Int64: return read_block<std::int64_t>(block_x, block_y, data);
              case GDT_UInt64: return read_block<std::uint64_t>(block_x, block_y, data);
              case GDT_Float32: return read_block<float>(block_x, block_y, data);
              case GDT_Float64: return read_block<double>(block_x, block_y, data);
              default:
                CPLError(CE_Failure, CPLE_NotSupported, "Unsupported GDAL source type");
                return CE_Failure;
            }
          } catch (const std::exception& error) {
            CPLError(CE_Failure, CPLE_AppDefined,
              "Could not convert buffered GDAL block: %s", error.what());
            return CE_Failure;
          } catch (...) {
            CPLError(CE_Failure, CPLE_AppDefined,
              "Could not convert buffered GDAL block: unknown exception");
            return CE_Failure;
          }
        }

      private:
        template<class Native>
        CPLErr read_block(int block_x, int block_y, void* data)
        {
          auto band = this->m_raster.get_band();
          auto* output = static_cast<T*>(data);
          std::fill_n(output, static_cast<std::size_t>(this->nBlockXSize) *
            this->nBlockYSize, T{});
          const int first_col = block_x * this->nBlockXSize;
          const int first_row = block_y * this->nBlockYSize;
          const int cols = std::min(this->nBlockXSize, this->nRasterXSize - first_col);
          const int rows = std::min(this->nBlockYSize, this->nRasterYSize - first_row);
          const int x0 = this->m_raster.get_first_col() + first_col;
          const int y0 = this->m_raster.get_first_row() + first_row;
          const int x1 = x0 + cols;
          const int y1 = y0 + rows;
          std::vector<Native> native(static_cast<std::size_t>(m_native_cols) * m_native_rows);
          for (int by = y0 / m_native_rows; by <= (y1 - 1) / m_native_rows; ++by) {
            for (int bx = x0 / m_native_cols; bx <= (x1 - 1) / m_native_cols; ++bx) {
              const auto result = band->ReadBlock(bx, by, native.data());
              if (result != CE_None) return result;
              const int block_col = bx * m_native_cols;
              const int block_row = by * m_native_rows;
              const int left = std::max(x0, block_col);
              const int top = std::max(y0, block_row);
              const int right = static_cast<int>(std::min<std::int64_t>(x1,
                static_cast<std::int64_t>(block_col) + m_native_cols));
              const int bottom = static_cast<int>(std::min<std::int64_t>(y1,
                static_cast<std::int64_t>(block_row) + m_native_rows));
              for (int row = top; row < bottom; ++row) {
                const auto* in = native.data() +
                  static_cast<std::size_t>(row - block_row) * m_native_cols + left - block_col;
                auto* out = output +
                  static_cast<std::size_t>(row - y0) * this->nBlockXSize + left - x0;
                std::transform(in, in + (right - left), out,
                  [](Native value) { return static_cast<T>(value); });
              }
            }
          }
          return CE_None;
        }

        int m_native_cols;
        int m_native_rows;
      };

      class buffered_raster_dataset : public GDALDataset
      {
      public:
        template<buffered_pixel_type T, class Raster>
        buffered_raster_dataset(std::in_place_type_t<T>, Raster raster)
        {
          if (raster.rows() <= 0 || raster.cols() <= 0) {
            throw std::invalid_argument("buffered raster dimensions must be positive");
          }
          nRasterXSize = raster.cols();
          nRasterYSize = raster.rows();
          eAccess = GA_ReadOnly;

          if constexpr (requires { raster.get_geo_transform(m_transform.data()); }) {
            m_has_transform = raster.get_geo_transform(m_transform.data()) == CE_None;
          }
          if constexpr (requires { raster.get_band(); }) {
            auto band = raster.get_band();
            if (band && band->GetDataset() && band->GetDataset()->GetSpatialRef()) {
              m_spatial_ref.reset(band->GetDataset()->GetSpatialRef()->Clone());
            }
          }
          std::optional<T> nodata;
          if constexpr (requires { raster.get_nodata_value(); }) {
            nodata = raster.get_nodata_value();
          }
          SetBand(1, make_band<T>(this, std::move(raster), nodata));
        }

#if GDAL_VERSION_NUM >= GDAL_COMPUTE_VERSION(3, 12, 0)
        CPLErr GetGeoTransform(GDALGeoTransform& transform) const override
        {
          if (!m_has_transform) return CE_Failure;
          transform = GDALGeoTransform(m_transform.data());
          return CE_None;
        }
#else
        CPLErr GetGeoTransform(double* transform) override
        {
          if (!m_has_transform) return CE_Failure;
          std::copy(m_transform.begin(), m_transform.end(), transform);
          return CE_None;
        }
#endif

        const OGRSpatialReference* GetSpatialRef() const override
        {
          return m_spatial_ref.get();
        }

      private:
        template<buffered_pixel_type T, class Raster>
        static GDALRasterBand* make_band(GDALDataset* dataset, Raster raster,
          std::optional<T> nodata)
        {
          return new buffered_raster_band<T, Raster>(dataset, std::move(raster), nodata);
        }

        template<buffered_pixel_type T, iteration_type I, access A>
        static GDALRasterBand* make_band(GDALDataset* dataset,
          gdal_raster_view<T, I, A> raster, std::optional<T> nodata)
        {
          auto band = raster.get_band();
          int cols = 0, rows = 0;
          band->GetBlockSize(&cols, &rows);
          const auto type = band->GetRasterDataType();
          const bool supported = type == GDT_Byte || type == GDT_Int16 ||
            type == GDT_UInt16 || type == GDT_Int32 || type == GDT_UInt32 ||
            type == GDT_Int64 || type == GDT_UInt64 || type == GDT_Float32 ||
            type == GDT_Float64;
          constexpr std::int64_t max_temporary_bytes = 16 * 1024 * 1024;
          const auto native_pixels = static_cast<std::int64_t>(cols) * rows;
          const auto total_pixels = static_cast<std::int64_t>(band->GetXSize()) * band->GetYSize();
          if (band->GetAccess() == GA_ReadOnly && supported && cols > 0 && rows > 0 &&
              native_pixels < total_pixels &&
              native_pixels <= max_temporary_bytes / GDALGetDataTypeSizeBytes(type) &&
              native_pixels <= max_temporary_bytes / sizeof(T)) {
            return new buffered_gdal_raster_band<T, I, A>(dataset, std::move(raster), nodata);
          }
          return new buffered_raster_band<T, gdal_raster_view<T, I, A>>(
            dataset, std::move(raster), nodata);
        }

        std::array<double, 6> m_transform{};
        bool m_has_transform = false;
        std::unique_ptr<OGRSpatialReference> m_spatial_ref;
      };
    }

    // Not thread-safe. The source must produce the same values on
    // repeated, out-of-order sub_raster reads and retain neighborhood context.
    // Externally owned input data must outlive the views and remain unchanged.
    // Iterators must not outlive the particular view that produced them.
    // Optional pixels require an explicit conversion and NoData policy.
    // Uncasted GDAL sources reuse their band, including its access mode and
    // full extent. Release all iterators before flushing a writable view.
    template<detail::buffered_pixel_type T, access AccessType = access::read_only,
      iteration_type IterationType = iteration_type::multi_pass>
    class buffered_raster_view
      : public std::ranges::view_interface<buffered_raster_view<T, AccessType, IterationType>>,
        public gdal_raster_view_base
    {
      using view_type = uncasted_gdal_raster_view<T, IterationType, AccessType>;

    public:
      using value_type = T;
      using iterator = typename view_type::iterator;

      buffered_raster_view() = default;

      template<class Raster>
        requires (AccessType == access::read_only &&
          !std::same_as<Raster, buffered_raster_view> && detail::buffered_source<Raster, T>)
      explicit buffered_raster_view(Raster raster,
        std::integral_constant<access, AccessType> = {},
        std::integral_constant<iteration_type, IterationType> = {})
        : m_view(make_view(std::move(raster)))
      {}

      template<iteration_type SourceIteration>
        requires (AccessType == access::read_write)
      explicit buffered_raster_view(
        uncasted_gdal_raster_view<T, SourceIteration, access::read_write> raster,
        std::integral_constant<access, AccessType> = {},
        std::integral_constant<iteration_type, IterationType> = {})
        : m_view(make_view(std::move(raster)))
      {}

      template<access SourceAccess, iteration_type SourceIteration>
        requires (AccessType == access::read_only || SourceAccess == access::read_write)
      explicit buffered_raster_view(
        buffered_raster_view<T, SourceAccess, SourceIteration> raster,
        std::integral_constant<access, AccessType> = {},
        std::integral_constant<iteration_type, IterationType> = {})
        : m_view(reuse_band(raster))
      {}

      template<class Raster>
        requires (AccessType == access::read_only &&
          !std::same_as<Raster, buffered_raster_view> && detail::buffered_source<Raster, T>)
      explicit buffered_raster_view(Raster raster,
        std::integral_constant<iteration_type, IterationType>)
        : buffered_raster_view(std::move(raster))
      {}

      template<iteration_type SourceIteration>
        requires (AccessType == access::read_write)
      explicit buffered_raster_view(
        uncasted_gdal_raster_view<T, SourceIteration, access::read_write> raster,
        std::integral_constant<iteration_type, IterationType>)
        : buffered_raster_view(std::move(raster))
      {}

      template<access SourceAccess, iteration_type SourceIteration>
        requires (AccessType == access::read_only || SourceAccess == access::read_write)
      explicit buffered_raster_view(
        buffered_raster_view<T, SourceAccess, SourceIteration> raster,
        std::integral_constant<iteration_type, IterationType>)
        : buffered_raster_view(std::move(raster))
      {}

      iterator begin() const { return m_view.begin(); }
      iterator end() const { return m_view.end(); }
      int rows() const override { return m_view.rows(); }
      int cols() const override { return m_view.cols(); }
      int size() const override
      {
        const auto count = static_cast<std::int64_t>(rows()) * cols();
        if (count > std::numeric_limits<int>::max()) {
          throw std::length_error("buffered raster size exceeds the GDAL view interface limit");
        }
        return static_cast<int>(count);
      }
      int get_block_rows() const { return m_view.get_block_rows(); }
      int get_block_cols() const { return m_view.get_block_cols(); }
      int get_first_row() const { return m_view.get_first_row(); }
      int get_first_col() const { return m_view.get_first_col(); }
      std::shared_ptr<GDALRasterBand> get_band() const override { return m_view.get_band(); }
      CPLErr get_geo_transform(double* transform) const override
      {
        return m_view.get_geo_transform(transform);
      }
      std::optional<T> get_nodata_value() const { return m_view.get_nodata_value(); }
      void set_nodata_value(bool has_nodata, const T& value) const
        requires (AccessType == access::read_write)
      {
        auto band = m_view.get_band();
        if (!band) throw(gdal_raster_view_works_on_unitialized_band{});
        const auto result = has_nodata ? band->SetNoDataValue(value) : band->DeleteNoDataValue();
        if (result != CE_None) throw(gdal_raster_view_set_nodata_value_failed{});
      }
      CPLErr flush() const
        requires (AccessType == access::read_write)
      {
        auto band = m_view.get_band();
        if (!band) throw(gdal_raster_view_works_on_unitialized_band{});
        CPLErrorReset();
        auto result = band->FlushCache();
        // GDAL can report a prior eviction error while returning CE_None.
        return result == CE_None && CPLGetLastErrorType() >= CE_Failure
          ? CE_Failure : result;
      }

      buffered_raster_view sub_raster(int row, int col, int rows, int cols) const
      {
        return buffered_raster_view(m_view.sub_raster(row, col, rows, cols), subview_tag{});
      }

    private:
      struct subview_tag {};

      buffered_raster_view(view_type view, subview_tag) : m_view(std::move(view)) {}

      template<iteration_type SourceIteration, access SourceAccess>
      static view_type make_view(uncasted_gdal_raster_view<T, SourceIteration, SourceAccess> raster)
      {
        auto band = raster.get_band();
        if (band && band->GetRasterDataType() != gdal_data_type<T>) {
          throw std::invalid_argument("uncasted GDAL raster data type does not match pixel type");
        }
        if constexpr (AccessType == access::read_write) {
          if (!band || band->GetAccess() != GA_Update) {
            throw std::invalid_argument("writable buffered raster requires an updateable GDAL band");
          }
        }
        return reuse_band(raster);
      }

      template<class Raster>
      static view_type reuse_band(const Raster& raster)
      {
        if (raster.rows() <= 0 || raster.cols() <= 0) {
          throw std::invalid_argument("buffered raster dimensions must be positive");
        }
        view_type view(raster.get_band());
        return view.sub_raster(raster.get_first_row(), raster.get_first_col(),
          raster.rows(), raster.cols());
      }

      template<class Raster>
      static view_type make_view(Raster raster)
      {
        auto dataset = std::shared_ptr<detail::buffered_raster_dataset>(
          new detail::buffered_raster_dataset(std::in_place_type<T>, std::move(raster)),
          [](detail::buffered_raster_dataset* dataset) { GDALClose(dataset); });
        std::shared_ptr<GDALRasterBand> band(dataset, dataset->GetRasterBand(1));
        return view_type(std::move(band));
      }

      view_type m_view;
    };

    template<class Raster>
    buffered_raster_view(Raster) ->
      buffered_raster_view<typename traits<Raster>::value_type>;

    template<class Raster, access AccessType>
    buffered_raster_view(Raster, std::integral_constant<access, AccessType>) ->
      buffered_raster_view<typename traits<Raster>::value_type, AccessType>;

    template<class Raster, iteration_type IterationType>
    buffered_raster_view(Raster, std::integral_constant<iteration_type, IterationType>) ->
      buffered_raster_view<typename traits<Raster>::value_type, access::read_only, IterationType>;

    template<class Raster, access AccessType, iteration_type IterationType>
    buffered_raster_view(Raster, std::integral_constant<access, AccessType>,
      std::integral_constant<iteration_type, IterationType>) ->
      buffered_raster_view<typename traits<Raster>::value_type, AccessType, IterationType>;

    template<detail::buffered_pixel_type T, access AccessType = access::read_only,
      iteration_type IterationType = iteration_type::multi_pass, class Raster>
      requires detail::buffered_source<Raster, T> &&
        std::constructible_from<buffered_raster_view<T, AccessType, IterationType>, Raster>
    auto buffer_raster(Raster raster)
    {
      return buffered_raster_view<T, AccessType, IterationType>(std::move(raster));
    }
  }
}
