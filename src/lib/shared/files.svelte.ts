import type { SampleAsset } from "$lib/splice/types"
import type { SplicerrInsertTarget } from "../../types/reaper-bridge"
import { join, sep } from "@tauri-apps/api/path"
import { create, exists, mkdir } from "@tauri-apps/plugin-fs"
import { fetch } from "@tauri-apps/plugin-http"
import { Buffer } from "buffer"
import { encode } from "node-wav"

import { config, isSamplesDirValid, getEffectiveSamplesDir } from "$lib/shared/config.svelte"
import {
    buildPackCoverRelativePath,
    buildSampleRelativePath,
} from "$lib/shared/file-paths"
import { getDescrambledSampleURLWithOptions } from "./store.svelte"
import { decodeSamplePreview } from "./preview-audio"
import {
    getReaperApi,
    insertMediaFile,
    prepareInsertTarget,
    registerProjectMediaFile,
} from "../../shims/native-bridge"
import {
    buildLoopFitRenderPlan,
    type LoopFitRenderPlan,
    renderLoopFitAudio,
} from "./loop-fit.svelte"
import {
    buildDownloadManifestKey,
    createDownloadManifestEntry,
    findDownloadedSamplePathByRenderKey,
    findDownloadedSamplePathBySampleUuid,
    recordDownloadedSample,
} from "./download-manifest"
import {
    createCancelledError,
    isCancelledError,
    raceWithAbort,
    throwIfAborted,
} from "./cancellation"

globalThis.Buffer = Buffer // node-wav expects a global Buffer when running through Vite

const inFlightSavedSamples = new Map<string, Promise<string>>()
const reservedSampleSavePaths = new Set<string>()
const DEFAULT_BATCH_SAVE_CONCURRENCY = 4
const MAX_SAMPLE_PATH_COLLISION_ATTEMPTS = 10000

export interface SaveSamplesResult {
    failedSamples: Array<{
        error: Error
        sampleAsset: SampleAsset
    }>
    savedPaths: string[]
    skippedSamples: SampleAsset[]
    skippedPaths: string[]
}

export interface SaveAndInsertSamplesProgress {
    current: number
    phase: "inserting" | "saving"
    sampleAsset: SampleAsset
    total: number
}

export interface SaveAndInsertSamplesResult {
    failedSamples: Array<{
        error: Error
        phase: "insert" | "save"
        sampleAsset: SampleAsset
    }>
    insertedPaths: string[]
}

interface ScheduledSampleSaveResult {
    absolutePath: string | null
    error: Error | null
    sampleAsset: SampleAsset
}

function dedupeSampleAssets(sampleAssets: SampleAsset[]) {
    return sampleAssets.filter(
        (sampleAsset, index, items) =>
            items.findIndex((item) => item.uuid === sampleAsset.uuid) === index,
    )
}

function createConcurrencyLimitedRunner(limit: number, signal?: AbortSignal) {
    const queue: Array<{
        reject: (reason?: unknown) => void
        task: () => void
    }> = []
    let activeCount = 0

    const runNext = () => {
        if (signal?.aborted) {
            return
        }

        while (activeCount < limit && queue.length > 0) {
            const entry = queue.shift()
            if (!entry) {
                continue
            }

            activeCount += 1
            entry.task()
        }
    }

    signal?.addEventListener("abort", () => {
        while (queue.length > 0) {
            const entry = queue.shift()
            entry?.reject(createCancelledError())
        }
    })

    return async function runWithLimit<T>(task: () => Promise<T>) {
        if (signal?.aborted) {
            throw createCancelledError()
        }

        return await new Promise<T>((resolve, reject) => {
            queue.push({
                reject,
                task: () => {
                    if (signal?.aborted) {
                        activeCount = Math.max(0, activeCount - 1)
                        reject(createCancelledError())
                        runNext()
                        return
                    }

                    void task()
                        .then(resolve)
                        .catch(reject)
                        .finally(() => {
                            activeCount = Math.max(0, activeCount - 1)
                            runNext()
                        })
                },
            })

            runNext()
        })
    }
}

function normalizeUnknownError(error: unknown) {
    return error instanceof Error ? error : new Error(String(error))
}

function resolveBatchSaveConcurrency(requestedConcurrency?: number) {
    const normalizedConcurrency = Math.max(
        1,
        Math.floor(requestedConcurrency ?? DEFAULT_BATCH_SAVE_CONCURRENCY),
    )

    // Loop-fit can trigger project-key prompts, so keep that path serialized.
    if (config.download_mode === "fit_loops") {
        return 1
    }

    return normalizedConcurrency
}

function scheduleSampleSaveJobs(
    sampleAssets: SampleAsset[],
    options: {
        onProgress?: (progress: SaveAndInsertSamplesProgress) => void
        saveConcurrency?: number
        signal?: AbortSignal
    } = {},
) {
    const runSave = createConcurrencyLimitedRunner(
        resolveBatchSaveConcurrency(options.saveConcurrency),
        options.signal,
    )
    let completedSaveCount = 0

    return sampleAssets.map((sampleAsset, index) =>
        runSave(async (): Promise<ScheduledSampleSaveResult> => {
            try {
                const absolutePath = await saveSample(sampleAsset, {
                    ordinal: index + 1,
                    signal: options.signal,
                })
                return {
                    absolutePath,
                    error: null,
                    sampleAsset,
                }
            } catch (error) {
                if (isCancelledError(error)) {
                    throw error
                }

                return {
                    absolutePath: null,
                    error: normalizeUnknownError(error),
                    sampleAsset,
                }
            } finally {
                completedSaveCount += 1
                if (!options.signal?.aborted) {
                    options.onProgress?.({
                        current: completedSaveCount,
                        phase: "saving",
                        sampleAsset,
                        total: sampleAssets.length,
                    })
                }
            }
        }),
    )
}

function getSamplePack(sampleAsset: SampleAsset) {
    const pack = sampleAsset.parents.items[0]
    if (!pack) {
        throw new Error("Sample asset is missing pack metadata")
    }

    return pack
}

async function ensureFileDirectoryExists(filePath: string, signal?: AbortSignal) {
    const separator = sep()
    const dirs = filePath.split(separator).slice(0, -1)
    let currentPath = ""

    for (const dir of dirs) {
        throwIfAborted(signal)
        currentPath += dir + separator
        if (!(await exists(currentPath))) {
            throwIfAborted(signal)
            await mkdir(currentPath)
        }
    }
}

async function filterDownloadedSampleAssets(
    sampleAssets: SampleAsset[],
    samplesDir: string,
    signal?: AbortSignal,
) {
    const skippedPaths: string[] = []
    const skippedSamples: SampleAsset[] = []
    const pendingSamples: SampleAsset[] = []

    for (const sampleAsset of sampleAssets) {
        throwIfAborted(signal)
        const existingPath = await findDownloadedSamplePathBySampleUuid(
            samplesDir,
            sampleAsset.uuid,
            signal,
        )

        if (existingPath) {
            skippedSamples.push(sampleAsset)
            skippedPaths.push(existingPath)
            continue
        }

        pendingSamples.push(sampleAsset)
    }

    return {
        pendingSamples,
        skippedPaths,
        skippedSamples,
    }
}

async function ensureProjectMediaFileRegistered(
    absolutePath: string,
    signal?: AbortSignal,
) {
    throwIfAborted(signal)
    if (!getReaperApi()?.RegisterProjectMediaFile) {
        return
    }

    try {
        const registered = await raceWithAbort(
            registerProjectMediaFile(absolutePath),
            signal,
        )
        if (!registered) {
            console.warn(
                "REAPER did not register the saved project media file",
                absolutePath,
            )
        }
    } catch (error) {
        if (isCancelledError(error)) {
            throw error
        }

        console.warn(
            "Failed to register the saved project media file",
            absolutePath,
            error,
        )
    }
}

async function closeFileSafely(file: { close: () => Promise<unknown> }) {
    try {
        await file.close()
    } catch (error) {
        console.warn("Failed to close file handle cleanly", error)
    }
}

export async function absoluteSamplePath(sampleAsset: SampleAsset, ordinal = 1) {
    if (!config.samples_dir) {
        throw new Error("Samples directory is not set")
    }

    if (!isSamplesDirValid()) {
        throw new Error("Samples directory is invalid")
    }

    return await join(
        config.samples_dir,
        buildSampleRelativePath(sampleAsset, { ordinal }),
    )
}

async function absoluteSampleVariantPath(
    sampleAsset: SampleAsset,
    renderPlan: LoopFitRenderPlan,
    ordinal = 1,
) {
    if (!config.samples_dir) {
        throw new Error("Samples directory is not set")
    }

    if (!isSamplesDirValid()) {
        throw new Error("Samples directory is invalid")
    }

    return await join(
        config.samples_dir,
        buildSampleRelativePath(sampleAsset, {
            bpm:
                renderPlan.mode === "fit_loops"
                    ? renderPlan.targetTempoBpm
                    : undefined,
            chordType:
                renderPlan.mode === "fit_loops"
                    ? renderPlan.targetChordType
                    : undefined,
            key:
                renderPlan.mode === "fit_loops"
                    ? renderPlan.targetKey
                    : undefined,
            ordinal,
        }),
    )
}

function getReservedSampleSavePathKey(absolutePath: string) {
    return absolutePath.trim().toLowerCase()
}

async function resolveWritableSampleVariantPath(
    sampleAsset: SampleAsset,
    renderPlan: LoopFitRenderPlan,
    startingOrdinal: number,
    signal?: AbortSignal,
) {
    let ordinal = Math.max(1, Math.floor(startingOrdinal))

    for (let attempt = 0; attempt < MAX_SAMPLE_PATH_COLLISION_ATTEMPTS; attempt += 1) {
        throwIfAborted(signal)
        const absolutePath = await absoluteSampleVariantPath(
            sampleAsset,
            renderPlan,
            ordinal,
        )
        const reservedPathKey = getReservedSampleSavePathKey(absolutePath)

        if (!reservedSampleSavePaths.has(reservedPathKey) && !(await exists(absolutePath))) {
            reservedSampleSavePaths.add(reservedPathKey)
            return {
                absolutePath,
                release: () => reservedSampleSavePaths.delete(reservedPathKey),
            }
        }

        ordinal += 1
    }

    throw new Error("Could not find an available sample filename.")
}

async function decodePreviewToChannels(
    sampleAsset: SampleAsset,
    signal?: AbortSignal,
) {
    const blobURL = await getDescrambledSampleURLWithOptions(sampleAsset, {
        signal,
    })
    throwIfAborted(signal)
    const decoded = await decodeSamplePreview(blobURL, sampleAsset)
    throwIfAborted(signal)
    return decoded
}

export async function saveSample(
    sampleAsset: SampleAsset,
    options: { ordinal?: number; signal?: AbortSignal } = {},
) {
    throwIfAborted(options.signal)
    const samplesDir = await getEffectiveSamplesDir()
    config.samples_dir = samplesDir
    throwIfAborted(options.signal)
    const renderPlan = await buildLoopFitRenderPlan(sampleAsset)
    throwIfAborted(options.signal)
    const ordinal = options.ordinal ?? 1
    const renderKey = buildDownloadManifestKey(sampleAsset.uuid, renderPlan.suffix)
    const existingDownloadedPath = await findDownloadedSamplePathByRenderKey(
        samplesDir,
        renderKey,
        options.signal,
    )

    if (existingDownloadedPath) {
        await ensureProjectMediaFileRegistered(
            existingDownloadedPath,
            options.signal,
        )
        return existingDownloadedPath
    }

    const saveKey = renderKey
    const existingSave = inFlightSavedSamples.get(saveKey)
    if (existingSave) {
        return await raceWithAbort(existingSave, options.signal)
    }

    const nextSave = (async () => {
        throwIfAborted(options.signal)
        const writablePath = await resolveWritableSampleVariantPath(
            sampleAsset,
            renderPlan,
            ordinal,
            options.signal,
        )
        const { absolutePath } = writablePath
        throwIfAborted(options.signal)

        if (!absolutePath) {
            throw new Error("Invalid sample path")
        }

        try {
            const decoded = await decodePreviewToChannels(
                sampleAsset,
                options.signal,
            )
            throwIfAborted(options.signal)
            const renderedChannels =
                renderPlan.mode === "fit_loops"
                    ? renderLoopFitAudio(
                          decoded.channels,
                          renderPlan.tempoRatio,
                          renderPlan.pitchSemitones,
                      )
                    : decoded.channels
            throwIfAborted(options.signal)

            const wavData = new Uint8Array(
                encode(renderedChannels as readonly ArrayBuffer[], {
                    bitDepth: 16,
                    sampleRate: decoded.sampleRate,
                }),
            )
            throwIfAborted(options.signal)

            console.log("Sample converted, saving at", absolutePath)

            await ensureFileDirectoryExists(absolutePath, options.signal)
            throwIfAborted(options.signal)

            const file = await create(absolutePath)
            try {
                throwIfAborted(options.signal)
                await file.write(wavData)
            } finally {
                await closeFileSafely(file)
            }
            throwIfAborted(options.signal)
            await ensureProjectMediaFileRegistered(absolutePath, options.signal)
            await recordDownloadedSample(
                samplesDir,
                createDownloadManifestEntry({
                    renderKey,
                    renderMode: renderPlan.mode,
                    renderSuffix: renderPlan.suffix,
                    sampleAsset,
                    savedPath: absolutePath,
                }),
                options.signal,
            )

            console.log("Sample saved successfully")
        } finally {
            writablePath.release()
        }

        return absolutePath
    })()

    inFlightSavedSamples.set(saveKey, nextSave)

    try {
        return await raceWithAbort(nextSave, options.signal)
    } finally {
        inFlightSavedSamples.delete(saveKey)
    }
}

export async function saveSamples(
    sampleAssets: SampleAsset[],
    options: {
        onProgress?: (progress: SaveAndInsertSamplesProgress) => void
        saveConcurrency?: number
        signal?: AbortSignal
        skipDownloaded?: boolean
    } = {},
): Promise<SaveSamplesResult> {
    throwIfAborted(options.signal)
    const samplesDir = await getEffectiveSamplesDir()
    config.samples_dir = samplesDir
    throwIfAborted(options.signal)

    const savedPaths: string[] = []
    const failedSamples: SaveSamplesResult["failedSamples"] = []
    const uniqueSampleAssets = dedupeSampleAssets(sampleAssets)
    const { pendingSamples, skippedPaths, skippedSamples } = options.skipDownloaded
        ? await filterDownloadedSampleAssets(
              uniqueSampleAssets,
              samplesDir,
              options.signal,
          )
        : {
              pendingSamples: uniqueSampleAssets,
              skippedPaths: [],
              skippedSamples: [],
          }
    const scheduledSaveJobs = scheduleSampleSaveJobs(pendingSamples, {
        onProgress: options.onProgress,
        saveConcurrency: options.saveConcurrency,
        signal: options.signal,
    })
    const saveResults = await Promise.all(scheduledSaveJobs)
    throwIfAborted(options.signal)

    for (const [index, saveResult] of saveResults.entries()) {
        const sampleAsset = pendingSamples[index]

        if (saveResult.absolutePath) {
            savedPaths.push(saveResult.absolutePath)
            continue
        }

        const normalizedError =
            saveResult.error ?? new Error("Failed to save sample")

        console.error(
            "Failed to save sample to project media",
            sampleAsset.uuid,
            sampleAsset.name,
            normalizedError,
        )

        failedSamples.push({
            error: normalizedError,
            sampleAsset,
        })
    }

    return {
        failedSamples,
        savedPaths,
        skippedSamples,
        skippedPaths,
    }
}

export async function saveAndInsertSamples(
    sampleAssets: SampleAsset[],
    options: {
        insertTarget?: SplicerrInsertTarget | null
        onProgress?: (progress: SaveAndInsertSamplesProgress) => void
        saveConcurrency?: number
        signal?: AbortSignal
    } = {},
): Promise<SaveAndInsertSamplesResult> {
    throwIfAborted(options.signal)
    config.samples_dir = await getEffectiveSamplesDir()
    throwIfAborted(options.signal)

    const insertedPaths: string[] = []
    const failedSamples: SaveAndInsertSamplesResult["failedSamples"] = []
    const uniqueSampleAssets = dedupeSampleAssets(sampleAssets)

    if (options.insertTarget) {
        const targetPrepared = await raceWithAbort(
            prepareInsertTarget(options.insertTarget),
            options.signal,
        )
        if (!targetPrepared) {
            throw new Error(
                "Failed to prepare the queued REAPER track and cursor target.",
            )
        }
    }

    const scheduledSaveJobs = scheduleSampleSaveJobs(uniqueSampleAssets, {
        onProgress: options.onProgress,
        saveConcurrency: options.saveConcurrency,
        signal: options.signal,
    })

    let targetRestoredForInsert = !options.insertTarget

    for (const [index, sampleAsset] of uniqueSampleAssets.entries()) {
        if (options.signal?.aborted) {
            throw createCancelledError()
        }

        const saveResult = await scheduledSaveJobs[index]
        throwIfAborted(options.signal)
        if (!saveResult.absolutePath) {
            const normalizedError =
                saveResult.error ?? new Error("Failed to save sample")

            console.error(
                "Failed to save sample before insert",
                sampleAsset.uuid,
                sampleAsset.name,
                normalizedError,
            )

            failedSamples.push({
                error: normalizedError,
                phase: "save",
                sampleAsset,
            })
            continue
        }

        try {
            if (options.insertTarget && !targetRestoredForInsert) {
                const targetPrepared = await raceWithAbort(
                    prepareInsertTarget(options.insertTarget),
                    options.signal,
                )
                if (!targetPrepared) {
                    throw new Error(
                        "Failed to restore the queued REAPER track and cursor target before insert.",
                    )
                }
                targetRestoredForInsert = true
            }

            throwIfAborted(options.signal)
            options.onProgress?.({
                current: index + 1,
                phase: "inserting",
                sampleAsset,
                total: uniqueSampleAssets.length,
            })

            const inserted = await raceWithAbort(
                insertMediaFile(saveResult.absolutePath),
                options.signal,
            )
            throwIfAborted(options.signal)
            if (!inserted) {
                throw new Error(
                    "Failed to insert saved media into the current project",
                )
            }
        } catch (error) {
            const normalizedError = normalizeUnknownError(error)

            console.error(
                "Failed to insert saved sample",
                sampleAsset.uuid,
                sampleAsset.name,
                normalizedError,
            )

            failedSamples.push({
                error: normalizedError,
                phase: "insert",
                sampleAsset,
            })
            continue
        }

        insertedPaths.push(saveResult.absolutePath)
    }

    return {
        failedSamples,
        insertedPaths,
    }
}

export async function saveAndInsertSample(sampleAsset: SampleAsset) {
    config.samples_dir = await getEffectiveSamplesDir()
    const absolutePath = await saveSample(sampleAsset)
    const inserted = await insertMediaFile(absolutePath)

    if (!inserted) {
        throw new Error("Failed to insert saved media into the current project")
    }

    return absolutePath
}

export async function absolutePackImagePath(sampleAsset: SampleAsset) {
    if (!config.samples_dir) {
        throw new Error("Samples directory is not set")
    }

    if (!isSamplesDirValid()) {
        throw new Error("Samples directory is invalid")
    }

    const pack = getSamplePack(sampleAsset)
    return await join(config.samples_dir, buildPackCoverRelativePath(pack))
}

export async function savePackImage(sampleAsset: SampleAsset) {
    config.samples_dir = await getEffectiveSamplesDir()
    const pack = getSamplePack(sampleAsset)
    const packImageUrl = pack.files[0]?.url

    if (!packImageUrl) {
        return null
    }

    const absolutePath = await absolutePackImagePath(sampleAsset)

    if (!absolutePath) {
        throw new Error("Invalid cover path")
    }

    if (await exists(absolutePath)) {
        console.log("Pack image already exists at", absolutePath)
        return absolutePath
    }

    try {
        const response = await fetch(packImageUrl)
        if (!response.ok) {
            throw new Error("Failed to fetch image")
        }

        const buffer = await response.arrayBuffer()

        console.log("Saving pack image at", absolutePath)

        await ensureFileDirectoryExists(absolutePath)

        const file = await create(absolutePath)
        try {
            await file.write(new Uint8Array(buffer))
        } finally {
            await closeFileSafely(file)
        }

        console.log("Pack image saved")

        return absolutePath
    } catch (error: unknown) {
        console.log(error instanceof Error ? error.message : String(error))
        if (
            error instanceof TypeError &&
            (error.message.includes("Failed to fetch") ||
                error.message.includes("Load failed"))
        ) {
            console.warn(
                "CORS or network issue while fetching the pack image",
                error,
            )
            return null
        }

        throw error
    }
}
