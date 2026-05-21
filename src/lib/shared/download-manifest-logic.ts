import type { SampleAsset } from "../splice/types"

export const DOWNLOAD_MANIFEST_FILE_NAME = ".splicerr-manifest.json"
export const DOWNLOAD_MANIFEST_VERSION = 1
const BASIC_RENDER_KEY = "basic"

export interface DownloadManifestEntry {
    assetCategorySlug: SampleAsset["asset_category_slug"]
    bpm: number | null
    chordType: string | null
    fileName: string
    key: string | null
    packName: string | null
    packUuid: string | null
    renderKey: string
    renderMode: "basic" | "fit_loops"
    renderSuffix: string
    sampleName: string
    sampleUuid: string
    savedAt: string
    savedPath: string
    tags: string[]
}

export interface DownloadManifestFile {
    entries: DownloadManifestEntry[]
    updatedAt: string
    version: number
}

export function createEmptyDownloadManifest(): DownloadManifestFile {
    return {
        entries: [],
        updatedAt: new Date(0).toISOString(),
        version: DOWNLOAD_MANIFEST_VERSION,
    }
}

export function buildDownloadManifestKey(sampleUuid: string, renderSuffix = "") {
    const normalizedSampleUuid = sampleUuid.trim()
    const normalizedRenderKey = renderSuffix.trim() || BASIC_RENDER_KEY
    return `${normalizedSampleUuid}::${normalizedRenderKey}`
}

export function getFileNameFromPath(path: string) {
    const normalizedPath = path.replaceAll("/", "\\")
    const parts = normalizedPath.split("\\").filter(Boolean)
    return parts.at(-1) ?? path
}

export function createDownloadManifestEntry({
    renderKey,
    renderMode,
    renderSuffix,
    sampleAsset,
    savedAt = new Date().toISOString(),
    savedPath,
}: {
    renderKey: string
    renderMode: DownloadManifestEntry["renderMode"]
    renderSuffix: string
    sampleAsset: SampleAsset
    savedAt?: string
    savedPath: string
}): DownloadManifestEntry {
    const pack = sampleAsset.parents.items[0]

    return {
        assetCategorySlug: sampleAsset.asset_category_slug,
        bpm: sampleAsset.bpm ?? null,
        chordType: sampleAsset.chord_type ?? null,
        fileName: getFileNameFromPath(savedPath),
        key: sampleAsset.key ?? null,
        packName: pack?.name ?? null,
        packUuid: pack?.uuid ?? null,
        renderKey,
        renderMode,
        renderSuffix,
        sampleName: sampleAsset.name,
        sampleUuid: sampleAsset.uuid,
        savedAt,
        savedPath,
        tags: sampleAsset.tags.map((tag) => tag.label),
    }
}

function isManifestEntry(value: unknown): value is DownloadManifestEntry {
    if (!value || typeof value !== "object") {
        return false
    }

    const entry = value as Partial<DownloadManifestEntry>
    return (
        typeof entry.renderKey === "string" &&
        typeof entry.sampleUuid === "string" &&
        typeof entry.savedPath === "string" &&
        typeof entry.sampleName === "string"
    )
}

export function parseDownloadManifestText(text: string): DownloadManifestFile {
    if (!text.trim()) {
        return createEmptyDownloadManifest()
    }

    try {
        const parsed = JSON.parse(text) as Partial<DownloadManifestFile>
        return {
            entries: Array.isArray(parsed.entries)
                ? parsed.entries.filter(isManifestEntry)
                : [],
            updatedAt:
                typeof parsed.updatedAt === "string"
                    ? parsed.updatedAt
                    : new Date(0).toISOString(),
            version:
                typeof parsed.version === "number"
                    ? parsed.version
                    : DOWNLOAD_MANIFEST_VERSION,
        }
    } catch {
        return createEmptyDownloadManifest()
    }
}

export function serializeDownloadManifest(manifest: DownloadManifestFile) {
    return JSON.stringify(
        {
            entries: manifest.entries,
            updatedAt: manifest.updatedAt,
            version: DOWNLOAD_MANIFEST_VERSION,
        },
        null,
        2,
    )
}

export function findDownloadManifestEntry(
    manifest: DownloadManifestFile,
    renderKey: string,
) {
    return manifest.entries.find((entry) => entry.renderKey === renderKey)
}

export function findDownloadManifestEntriesBySampleUuid(
    manifest: DownloadManifestFile,
    sampleUuid: string,
) {
    return manifest.entries.filter((entry) => entry.sampleUuid === sampleUuid)
}

export function removeDownloadManifestEntries(
    manifest: DownloadManifestFile,
    renderKeys: string[],
) {
    const renderKeySet = new Set(renderKeys)
    manifest.entries = manifest.entries.filter(
        (entry) => !renderKeySet.has(entry.renderKey),
    )
    manifest.updatedAt = new Date().toISOString()
}

export function upsertDownloadManifestEntry(
    manifest: DownloadManifestFile,
    entry: DownloadManifestEntry,
) {
    const existingIndex = manifest.entries.findIndex(
        (existingEntry) => existingEntry.renderKey === entry.renderKey,
    )

    if (existingIndex === -1) {
        manifest.entries.push(entry)
    } else {
        manifest.entries[existingIndex] = entry
    }

    manifest.updatedAt = new Date().toISOString()
    return manifest
}
