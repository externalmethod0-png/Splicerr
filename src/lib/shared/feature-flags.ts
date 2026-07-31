// Build-time feature flags. Vite statically replaces import.meta.env values, so
// disabled features are compiled out of the bundle entirely.
//
// The released extension is the no-batch build: batch downloading (bulk add to
// track, download queue, download multi-select) is off unless a build opts in
// with VITE_SPLICERR_BATCH=1.
export const batchDownloadsEnabled = import.meta.env.VITE_SPLICERR_BATCH === "1"
