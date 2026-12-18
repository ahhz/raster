
//=======================================================================
// Copyright 2015-2017
// Author: Alex Hagen-Zanker
// University of Surrey
//
// Distributed under the MIT Licence (http://opensource.org/licenses/MIT)
//=======================================================================

#pragma once

#include <pronto/raster/optional.h>

#include <numeric>
#include <map>
#include <utility>
#include <vector>

namespace pronto {
  namespace raster {

    struct counted_vector
    {
      void increment(int index, double w)
      {
        counts[index] += w;
      }

      void decrement(int index, double w)
      {
        counts[index] -= w;
      }

      std::map<int, double> counts;
    };
    struct shannon_diversity
    {
      using value_type = int;
      using weight_type = double;

      void add_sample(const value_type& v, const weight_type& w)
      {
        cv.increment(v, w);
      }

      void add_sample(const value_type& v)
      {
        cv.increment(v, 1.0);
      }

      void subtract_sample(const value_type& v, const weight_type& w)
      {
         cv.decrement(v, w);
      }

      void subtract_sample(const value_type& v)
      {
        cv.decrement(v, 1.0);
      }

      void add_subtotal(const shannon_diversity& subtotal, const weight_type& w)
      {
        for (const auto& [category, count] : subtotal.cv.counts) {
          add_sample(category, count * w);
        }
      }

      void add_subtotal(const shannon_diversity& subtotal)
      {
        for (const auto& [category, count] : subtotal.cv.counts) {
          add_sample(category, count);
        }
      }

      void subtract_subtotal(const shannon_diversity& subtotal, const weight_type& w)
      {
        for (const auto& [category, count] : subtotal.cv.counts) {
          subtract_sample(category, count * w);
        }
      }

      void subtract_subtotal(const shannon_diversity& subtotal)
      {
        for (const auto& [category, count] : subtotal.cv.counts) {
          subtract_sample(category, count);
        }
      }

      double extract() const
      {
        double sum = 0;
        for (const auto& [category, count] : cv.counts) {
          (void) category;
          sum += count;
        }
        double h = 0;
        for (const auto& [category, count] : cv.counts) {
          (void) category;
          if (count > 0) {
            const double pi = count / sum;
            h -= pi * std::log(pi);
          }
        }
        return h;
      }
      counted_vector cv;
    };

    struct shannon_diversity_generator
    {
      using indicator = shannon_diversity;
      indicator operator()() const
      {
        return indicator{};
      }
    };
  }
}
