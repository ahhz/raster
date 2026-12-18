//=======================================================================
// Copyright 2026
// Distributed under the MIT Licence (http://opensource.org/licenses/MIT)
//=======================================================================

#pragma once

#include <pronto/raster/optional.h>
#include <pronto/raster/patch_raster_transform.h>

#include <map>

namespace pronto {
  namespace raster {

    struct mean_patch_size
    {
      void add_sample(const patch_info& patch)
      {
        auto& occurrences = m_patch_occurrences[patch.m_id];
        if (occurrences++ == 0) {
          m_sum += patch.m_area;
          ++m_count;
          m_patch_areas[patch.m_id] = patch.m_area;
        }
      }

      void subtract_sample(const patch_info& patch)
      {
        auto found = m_patch_occurrences.find(patch.m_id);
        if (found != m_patch_occurrences.end() && --found->second == 0) {
          m_sum -= patch.m_area;
          --m_count;
          m_patch_occurrences.erase(found);
          m_patch_areas.erase(patch.m_id);
        }
      }

      void add_subtotal(const mean_patch_size& subtotal)
      {
        for (const auto& [id, occurrences] : subtotal.m_patch_occurrences) {
          auto& combined_occurrences = m_patch_occurrences[id];
          if (combined_occurrences == 0) {
            const auto& patch_area = subtotal.m_patch_areas.at(id);
            m_sum += patch_area;
            ++m_count;
            m_patch_areas[id] = patch_area;
          }
          combined_occurrences += occurrences;
        }
      }

      void subtract_subtotal(const mean_patch_size& subtotal)
      {
        for (const auto& [id, occurrences] : subtotal.m_patch_occurrences) {
          auto found = m_patch_occurrences.find(id);
          if (found != m_patch_occurrences.end()) {
            found->second -= occurrences;
            if (found->second <= 0) {
              m_sum -= m_patch_areas.at(id);
              --m_count;
              m_patch_occurrences.erase(found);
              m_patch_areas.erase(id);
            }
          }
        }
      }

      std::optional<double> extract() const
      {
        if (m_count == 0) return std::nullopt;
        return m_sum / m_count;
      }

      double m_sum = 0.0;
      int m_count = 0;
      std::map<int, int> m_patch_occurrences;
      std::map<int, int> m_patch_areas;
    };

    struct mean_patch_size_generator
    {
      using indicator = mean_patch_size;

      indicator operator()() const
      {
        return indicator{};
      }
    };
  }
}
