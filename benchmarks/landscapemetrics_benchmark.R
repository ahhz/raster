args <- commandArgs(trailingOnly = TRUE)

if (length(args) < 4) {
    stop("Usage: landscapemetrics_benchmark.R input.tif output_dir repeats [shape] width...")
}

if (!requireNamespace("terra", quietly = TRUE) ||
    !requireNamespace("landscapemetrics", quietly = TRUE)) {
    stop("Install terra and landscapemetrics before running this comparison.")
}

input_path <- args[[1]]
output_dir <- args[[2]]
repeats <- as.integer(args[[3]])
if (args[[4]] %in% c("square", "circle")) {
    shape <- args[[4]]
    remaining <- args[-(1:4)]
} else {
    shape <- "square"
    remaining <- args[-(1:3)]
}
metric <- "lsm_l_shdi"
if (length(remaining) > 0 && remaining[[1]] %in% c("lsm_l_shdi", "lsm_l_iji", "lsm_l_area_mn")) {
    metric <- remaining[[1]]
    remaining <- remaining[-1]
}
widths <- as.integer(remaining)
if (!length(widths) || any(is.na(widths)) || any(widths < 1) || any(widths %% 2 == 0)) {
    stop("Provide one or more positive odd window widths.")
}

dir.create(output_dir, recursive = TRUE, showWarnings = FALSE)
landscape <- terra::rast(input_path)
timings <- vector("list", length(widths))

for (i in seq_along(widths)) {
    width <- widths[[i]]
    radius <- (width - 1) / 2
    window <- matrix(1, nrow = width, ncol = width)
    if (shape == "circle") {
        offsets <- seq.int(-radius, radius)
        window[outer(offsets^2, offsets^2, "+") > radius^2] <- NA
    }
    elapsed <- numeric(repeats)
    output <- NULL

    for (repeat_index in seq_len(repeats)) {
        start <- proc.time()[["elapsed"]]
        result <- landscapemetrics::window_lsm(
            landscape,
            window = window,
            what = metric,
            progress = FALSE,
            directions = 4,
            resolution = c(100, 100),
            verbose = FALSE
        )[[1]][[1]]
        result_values <- terra::values(result, mat = TRUE)
        elapsed[[repeat_index]] <- proc.time()[["elapsed"]] - start

        if (nrow(result_values) != terra::ncell(landscape)) {
            stop("landscapemetrics returned an unexpected number of cells.")
        }
        output <- result
    }

    terra::writeRaster(
        output,
        filename = file.path(output_dir, paste0("landscapemetrics_", sub("lsm_l_", "", metric), "_", width, ".tif")),
        overwrite = TRUE
    )
    timings[[i]] <- data.frame(
        window_width_pixels = width,
        repeats = repeats,
        landscapemetrics_seconds = median(elapsed),
        landscapemetrics_version = as.character(utils::packageVersion("landscapemetrics")),
        terra_version = as.character(utils::packageVersion("terra"))
    )
}

utils::write.csv(
    do.call(rbind, timings),
    file = file.path(output_dir, "landscapemetrics_timings.csv"),
    row.names = FALSE
)
