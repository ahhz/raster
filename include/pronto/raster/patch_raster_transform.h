//
//=======================================================================
// Copyright 2015-2017
// Author: Alex Hagen-Zanker
// University of Surrey
//
// Distributed under the MIT Licence (http://opensource.org/licenses/MIT)
//=======================================================================
//
// This file contains the functions for delineating patches in the dataset. 
// For very large datasets this can cause trouble as the algorithm creates a 
// std::deque of cell values that can turn very large.
// Before using a std::deque (FIFO) we used a std::stack (LIFO), std::deque 
// keeps the stack/deque smaller and saves the day for the large CORINE dataset
//

#pragma once

#include <pronto/raster/optional.h>
#include <pronto/raster/io.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <memory>
#include <stdexcept>
#include <type_traits>  //is_same 
#include <utility>
#include <vector>


namespace pronto {
  namespace raster {

    enum class contiguity
    {
      queen,
      rook
    };
    
    using queen_contiguity = std::integral_constant<contiguity,contiguity::queen>;
    using rook_contiguity = std::integral_constant<contiguity, contiguity::rook>;

    inline constexpr std::size_t max_patch_count = 1'000'000;
    inline constexpr std::size_t max_patch_queue_size = 1'000'000;

    namespace detail {
      inline void validate_patch_queue_capacity(
        std::size_t size, std::size_t limit, bool& limit_exceeded)
      {
        if (limit_exceeded || size >= limit) {
          limit_exceeded = true;
          throw std::length_error(
            "patch labeling supports at most 1,000,000 queued flood-fill cells; "
            "reduce source_bounds or use a smaller source domain");
        }
      }

      class patch_labeling_queue
      {
      public:
        using coordinate = std::pair<int, int>;

        explicit patch_labeling_queue(bool& limit_exceeded,
          std::size_t limit = max_patch_queue_size)
          : m_limit_exceeded(limit_exceeded), m_limit(limit) {}

        void push_back(const coordinate& cell)
        {
          validate_patch_queue_capacity(m_cells.size(), m_limit, m_limit_exceeded);
          m_cells.push_back(cell);
        }

        bool empty() const { return m_cells.empty(); }
        coordinate front() const { return m_cells.front(); }
        void pop_front() { m_cells.pop_front(); }

      private:
        std::deque<coordinate> m_cells;
        bool& m_limit_exceeded;
        std::size_t m_limit;
      };
    }
    
    struct patch_info
    {
      int m_area;
      std::int64_t m_perimeter;
      int m_category;
      int m_id;
    };
  
    struct patch_info_lookup
    {
      patch_info_lookup() = default;
      patch_info_lookup(const patch_info_lookup&) = default;
      patch_info_lookup(patch_info_lookup&&) = default;
      patch_info_lookup& operator=(const patch_info_lookup&) = default;
      patch_info_lookup& operator=(patch_info_lookup&&) = default;

      patch_info_lookup(std::shared_ptr<std::vector<patch_info> > patch_info)
        : m_patch_info(patch_info)
      {}
    
      std::optional<patch_info> operator()(int index) const
      {
        if(index >= 0){
          return (*m_patch_info)[index];
        } else{
          return std::nullopt;
        }
      }
  
    private:
      std::shared_ptr<std::vector<patch_info> > m_patch_info;
    };

    inline void validate_patch_labeling_size(int rows, int cols)
    {
      if (rows < 0 || cols < 0) {
        throw std::invalid_argument("patch labeling dimensions must be non-negative");
      }
      const auto cell_count = static_cast<std::uint64_t>(rows) *
          static_cast<std::uint64_t>(cols);
      if (cell_count > static_cast<std::uint64_t>(std::numeric_limits<int>::max())) {
        throw std::length_error(
          "patch labeling supports at most INT_MAX source cells");
      }
    }

    template<class Raster, contiguity Contiguity>
    class patch_raster_transform
    {
      using full_patch_info_raster = transform_raster_view<patch_info_lookup,
        buffered_raster_view<int, access::read_write> >;
      using patch_info_raster = typename traits<full_patch_info_raster>::sub_raster;
 
    public:
      patch_raster_transform() = default;
      patch_raster_transform(const patch_raster_transform&) = default;
      patch_raster_transform(patch_raster_transform&&) = default;
      patch_raster_transform& operator=(patch_raster_transform&&) = default;
      patch_raster_transform& operator=(const patch_raster_transform&) = default;
    
      patch_raster_transform(Raster raster) 
        : m_raster(raster)
        , m_rows(raster.rows())
        , m_cols(raster.cols())
        , m_first_row(0)
        , m_first_col(0)
        , m_patch_queue_limit_exceeded(std::make_shared<bool>(false))
        , m_index_raster_initialized(false)
        , m_patch_raster_initialized(false)
      {
        validate_patch_labeling_size(m_rows, m_cols);
        create_index_raster();

        m_patch_info = std::make_shared<std::vector<patch_info> >();
        auto full = transform(patch_info_lookup(m_patch_info), m_index);
        m_patch_info_raster = full.sub_raster(m_first_row, m_first_col, m_rows, 
          m_cols);
      }
 
      using iterator = typename traits<patch_info_raster>::const_iterator;
    
      iterator begin() const
      {
        initialize();
        return m_patch_info_raster.begin();
      }
    
      iterator end() const
      {
        return m_patch_info_raster.end();
      }
      int cols() const
      {
        return m_cols;
      }

      int rows() const
      {
        return m_rows;
      }

      patch_raster_transform sub_raster(int first_row, int first_col, 
        int rows, int cols) const
      {
        auto out = patch_raster_transform();
        out.m_raster = m_raster;
        out.m_index = m_index;
        out.m_patch_info = m_patch_info;
        out.m_patch_queue_limit_exceeded = m_patch_queue_limit_exceeded;
        assert(m_index_raster_initialized);
        out.m_index_raster_initialized = m_index_raster_initialized;
        out.m_patch_raster_initialized = m_patch_raster_initialized;
        out.m_patch_info_raster = m_patch_info_raster.sub_raster(first_row, first_col, 
          rows, cols);
        out.m_first_row = m_first_row + first_row;
        out.m_first_col = m_first_col + first_col;
        out.m_rows = rows;
        out.m_cols = cols;
        return out;
      }

    private:
      using coordinate = std::pair<int, int>;

      static coordinate add(const coordinate& a, const coordinate& b ) 
      {
          return coordinate(a.first + b.first, a.second + b.second);
      }

      // returns the index in the full raster, not subraster
      int index(const coordinate& c) const
      {
        return c.first * m_raster.cols() + c.second; 
      }

      void create_index_raster()
      {
        m_index = create_temp<int>(m_raster.rows(), m_raster.cols());

        if (!m_index_raster_initialized) {
          m_index_raster_initialized = true;
          int nodata = -1;
          for (auto&& i : m_index) {
            i = nodata;
          }
        }
      }
      void initialize() const
      {
        detail::validate_patch_queue_capacity(
          0, max_patch_queue_size, *m_patch_queue_limit_exceeded);
        if (m_patch_raster_initialized) return;

        m_patch_raster_initialized = true;
        int nodata = -1;
        detail::patch_labeling_queue cell_stack(*m_patch_queue_limit_exceeded);

        static const coordinate N(-1, 0);
        static const coordinate S(1, 0);
        static const coordinate E(0, 1);
        static const coordinate W(0, -1);
        static const coordinate NW(-1, -1);
        static const coordinate NE(-1, 1);
        static const coordinate SW(1, -1);
        static const coordinate SE(1, 1);

        auto index_begin = m_index.begin();
        auto raster_begin = m_raster.begin();
        for (int i = m_first_row; i < m_first_row + m_rows; i++) {
          for (int j = m_first_col; j < m_first_col + m_cols; j++) {
            const coordinate coord(i, j);
            auto index_coord = index(coord);
            if (index_begin[index_coord] == nodata) {

              const auto& source_value = raster_begin[index_coord];
              if (!recursive_is_initialized(source_value)) {
                index_begin[index_coord] = -2;
                continue;
              }
              if (m_patch_info->size() >= max_patch_count) {
                m_patch_raster_initialized = false;
                throw std::length_error(
                  "patch labeling supports at most 1,000,000 patches; "
                  "reduce source_bounds or use a smaller source domain");
              }
              int this_val = static_cast<int>(recursive_get_value(source_value));
              int this_area = 1;
              std::int64_t this_perim = 0;
              int this_index = static_cast<int>(m_patch_info->size());

              index_begin[index_coord] = static_cast<int>(m_patch_info->size());
              cell_stack.push_back(coord);

              coordinate nb;

              auto rook_lambda = [&]()
              {
                auto index_nb = index(nb);
                const auto& neighbor_value = raster_begin[index_nb];
                if (!recursive_is_initialized(neighbor_value)) {
                  ++this_perim;
                }
                else if (recursive_get_value(neighbor_value) != this_val) {
                  ++this_perim;
                }
                else if (index_begin[index_nb] == nodata) {
                  cell_stack.push_back(nb);
                  ++this_area;
                  index_begin[index_nb] = this_index;
                }
              };

              auto queen_lambda = [&]()
              {
                auto index_nb = index(nb);
                const auto& neighbor_value = raster_begin[index_nb];
                if (recursive_is_initialized(neighbor_value)
                  && recursive_get_value(neighbor_value) == this_val
                  && index_begin[index_nb] == nodata) {
                  cell_stack.push_back(nb);
                  ++this_area;
                  index_begin[index_nb] = this_index;
                }
              };

              while (!cell_stack.empty()) {
                coordinate curr = cell_stack.front();
                cell_stack.pop_front();

                nb = add(curr, N); if (nb.first >= 0) rook_lambda();
                nb = add(curr, S); if (nb.first <= m_raster.rows() - 1) 
                  rook_lambda();
                nb = add(curr, W); if (nb.second >= 0) rook_lambda();
                nb = add(curr, E); if (nb.second <= m_raster.cols() - 1) 
                  rook_lambda();

                // compile time IF
                if (Contiguity == contiguity::queen) {
                  nb = add(curr, NW); if (nb.first >= 0 && nb.second >= 0) 
                    queen_lambda();
                  nb = add(curr, NE); if (nb.first >= 0 && nb.second <= 
                    m_raster.cols() - 1) queen_lambda();
                  nb = add(curr, SW); if (nb.first <= m_raster.rows() - 1 && 
                    nb.second >= 0) queen_lambda();
                  nb = add(curr, SE); if (nb.first <= m_raster.rows() - 1 && 
                    nb.second <= m_raster.cols() - 1) queen_lambda();
                }
              } // while

              patch_info patch;
              patch.m_area = this_area;
              patch.m_perimeter = this_perim;;
              patch.m_category = this_val;
              patch.m_id = this_index;

              m_patch_info->push_back(patch);
            } // if
          } // j
        } //i
      }
    
      Raster m_raster;
      mutable buffered_raster_view<int, access::read_write> m_index;

      // must be declared before m_patch_info_raster
      mutable std::shared_ptr< std::vector<patch_info> > m_patch_info; 
      std::shared_ptr<bool> m_patch_queue_limit_exceeded;
      mutable bool m_index_raster_initialized;
      mutable bool m_patch_raster_initialized;
      mutable patch_info_raster m_patch_info_raster;
      int m_first_row;
      int m_first_col;
      int m_rows;
      int m_cols;
    };

    template<class Raster, class Contiguity>
    patch_raster_transform<Raster, Contiguity::value> patch_raster(Raster r, Contiguity)
    {
          return patch_raster_transform<Raster, Contiguity::value>(r);
    }
  }  
}
