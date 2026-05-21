import { join } from "@tauri-apps/api/path"
import { exists, readTextFile, writeTextFile } from "@tauri-apps/plugin-fs"

import { throwIfAborted } from "./cancellation"
import {
    DOWNLOAD_MANIFEST_FILE_NAME,
    type DownloadManifestEntry,
    type DownloadManifestFile,
    buildDownloadManifestKey,
    createDownloadManifestEntry,
    createEmptyDownloadManifest,
    findDownloadManifestEntriesBySampleUuid,
    findDownloadManifestEntry,
    parseDownloadManifestText,
    removeDownloadManifestEntries,
    serializeDownloadManifest,
    upsertDownloadManifestEntry,
} from "./download-manifest-logic"

const manifestCache = new Map<string, DownloadManifestFile>()
const manifestWriteLocks = new Map<string, Promise<void>>()

function getSamplesDirKey(samplesDir: string) {
    return samplesDir.trim().toLowerCase()
}

async function getDownloadManifestPath(samplesDir: string) {
    return await join(samplesDir, DOWNLOAD_MANIFEST_FILE_NAME)
}

async function loadDownloadManifest(
    samplesDir: string,
    signal?: AbortSignal,
) {
    throwIfAborted(signal)
    const samplesDirKey = getSamplesDirKey(samplesDir)
    const cachedManifest = manifestCache.get(samplesDirKey)
    if (cachedManifest) {
        return cachedManifest
    }

    const manifestPath = await getDownloadManifestPath(samplesDir)
    throwIfAborted(signal)

    if (!(await exists(manifestPath))) {
        const emptyManifest = createEmptyDownloadManifest()
        manifestCache.set(samplesDirKey, emptyManifest)
        return emptyManifest
    }

    const manifest = parseDownloadManifestText(
        await readTextFile(manifestPath),
    )
    manifestCache.set(samplesDirKey, manifest)
    return manifest
}

async function saveDownloadManifest(
    samplesDir: string,
    manifest: DownloadManifestFile,
    signal?: AbortSignal,
) {
    throwIfAborted(signal)
    const samplesDirKey = getSamplesDirKey(samplesDir)
    const manifestPath = await getDownloadManifestPath(samplesDir)
    const previousWrite = manifestWriteLocks.get(samplesDirKey)

    const nextWrite = (previousWrite ?? Promise.resolve())
        .catch(() => undefined)
        .then(async () => {
            throwIfAborted(signal)
            await writeTextFile(
                manifestPath,
                serializeDownloadManifest(manifest),
            )
        })

    manifestWriteLocks.set(samplesDirKey, nextWrite)

    try {
        await nextWrite
    } finally {
        if (manifestWriteLocks.get(samplesDirKey) === nextWrite) {
            manifestWriteLocks.delete(samplesDirKey)
        }
    }
}

async function removeStaleManifestEntries(
    samplesDir: string,
    manifest: DownloadManifestFile,
    renderKeys: string[],
    signal?: AbortSignal,
) {
    if (renderKeys.length === 0) {
        return
    }

    removeDownloadManifestEntries(manifest, renderKeys)
    await saveDownloadManifest(samplesDir, manifest, signal)
}

export { buildDownloadManifestKey, createDownloadManifestEntry }

export async function findDownloadedSamplePathByRenderKey(
    samplesDir: string,
    renderKey: string,
    signal?: AbortSignal,
) {
    const manifest = await loadDownloadManifest(samplesDir, signal)
    const entry = findDownloadManifestEntry(manifest, renderKey)
    if (!entry) {
        return null
    }

    throwIfAborted(signal)
    if (await exists(entry.savedPath)) {
        return entry.savedPath
    }

    await removeStaleManifestEntries(samplesDir, manifest, [renderKey], signal)
    return null
}

export async function findDownloadedSamplePathBySampleUuid(
    samplesDir: string,
    sampleUuid: string,
    signal?: AbortSignal,
) {
    const manifest = await loadDownloadManifest(samplesDir, signal)
    const entries = findDownloadManifestEntriesBySampleUuid(
        manifest,
        sampleUuid,
    )
    const staleRenderKeys: string[] = []

    for (const entry of entries) {
        throwIfAborted(signal)
        if (await exists(entry.savedPath)) {
            if (staleRenderKeys.length > 0) {
                await removeStaleManifestEntries(
                    samplesDir,
                    manifest,
                    staleRenderKeys,
                    signal,
                )
            }
            return entry.savedPath
        }

        staleRenderKeys.push(entry.renderKey)
    }

    await removeStaleManifestEntries(
        samplesDir,
        manifest,
        staleRenderKeys,
        signal,
    )
    return null
}

export async function recordDownloadedSample(
    samplesDir: string,
    entry: DownloadManifestEntry,
    signal?: AbortSignal,
) {
    const manifest = await loadDownloadManifest(samplesDir, signal)
    upsertDownloadManifestEntry(manifest, entry)
    await saveDownloadManifest(samplesDir, manifest, signal)
}
