#include <nanobind/nanobind.h>

namespace nb = nanobind;

NB_MODULE(_pronto_core, module)
{
    module.doc() = "Native core for pronto-raster";
}
