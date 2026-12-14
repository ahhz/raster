#include <nanobind/nanobind.h>
#include <nanobind/stl/string.h>
#include <nanobind/stl/vector.h>
#include <pronto/raster/io.h>
#include <proj.h>

#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace nb = nanobind;

NB_MODULE(_pronto_core, module)
{
    module.doc() = "Native core for pronto-raster";
    module.def("_configure_proj_data", [](const std::vector<std::string>& paths) {
        std::vector<const char*> search_paths;
        search_paths.reserve(paths.size() + 1);
        for (const auto& path : paths) {
            search_paths.push_back(path.c_str());
        }
        // Explicit paths take precedence over PROJ's compiled-in data directory.
        proj_context_set_search_paths(nullptr, static_cast<int>(search_paths.size()), search_paths.data());
        search_paths.push_back(nullptr);
        OSRSetPROJSearchPaths(search_paths.data());
    });
    module.def("_verify_runtime", [](const char* path, const char* proj_database) {
        using dataset_ptr = std::unique_ptr<GDALDataset, decltype(&GDALClose)>;

        GDALAllRegister();
        if (!GetGDALDriverManager()->GetDriverByName("GTiff")) {
            throw std::runtime_error("GDAL GeoTIFF driver is unavailable");
        }
        dataset_ptr dataset(
            pronto::raster::detail::create_compressed_gdaldataset(path, 1, 1, GDT_Byte),
            &GDALClose);
        if (!dataset || !dataset->GetRasterBand(1)) {
            throw std::runtime_error("Could not create a GeoTIFF dataset");
        }

        unsigned char value = 42;
        if (dataset->GetRasterBand(1)->RasterIO(
                GF_Write, 0, 0, 1, 1, &value, 1, 1, GDT_Byte, 0, 0) != CE_None) {
            throw std::runtime_error("Could not write a GeoTIFF pixel");
        }
        dataset.reset();

        dataset.reset(static_cast<GDALDataset*>(GDALOpen(path, GA_ReadOnly)));
        value = 0;
        if (!dataset || !dataset->GetRasterBand(1) || dataset->GetRasterBand(1)->RasterIO(
                GF_Read, 0, 0, 1, 1, &value, 1, 1, GDT_Byte, 0, 0) != CE_None ||
            value != 42) {
            throw std::runtime_error("Could not read the GeoTIFF pixel");
        }

        std::unique_ptr<PJ_CONTEXT, decltype(&proj_context_destroy)> context(
            proj_context_create(), &proj_context_destroy);
        const char* database = context ? proj_context_get_database_path(context.get()) : nullptr;
        if (!database) {
            throw std::runtime_error("PROJ could not locate its database");
        }
        if (!std::filesystem::equivalent(database, proj_database)) {
            throw std::runtime_error(std::string("PROJ loaded a different database: ") + database);
        }

        OGRSpatialReference crs;
        if (crs.importFromEPSG(27700) != OGRERR_NONE) {
            throw std::runtime_error("Could not load EPSG:27700 from the PROJ database");
        }
    }, nb::call_guard<nb::gil_scoped_release>());
}
