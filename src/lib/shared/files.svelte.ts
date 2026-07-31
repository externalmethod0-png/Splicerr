import type { SampleAsset } from "$lib/splice/types"
import type { SplicerrInsertTarget } from "../../types/reaper-bridge"
import { join, sep } from "@tauri-apps/api/path"
import { create, exists, mkdir } from "@tauri-apps/plugin-fs"
import { fetch } from "@tauri-apps/plugin-http"
import { Buffer } from "buffer"
import { encode } from "node-wav"

import { config, isSamplesDirValid } from "$lib/shared/config.svelte"
import {
    buildPackCoverRelativePath,
    buildSampleRelativePath,
} from "$lib/shared/file-paths"
import { getDescrambledSampleURL } from "./store.svelte"
import { decodeSamplePreview } from "./preview-audio"
import {
    getReaperApi,
    insertMediaFile,
    prepareInsertTarget,
    registerProjectMediaFile,
} from "../../shims/native-bridge"
import {
    buildLoopFitRenderPlan,
    renderPlannedLoopFitAudio,
} from "./loop-fit.svelte"

globalThis.Buffer = Buffer // node-wav expects a global Buffer when running through Vite

const inFlightSavedSamples = new Map<string, Promise<string>>()
const DEFAULT_BATCH_SAVE_CONCURRENCY = 4

export interface SaveSamplesResult {
    failedSamples: Array<{
        error: Error
        sampleAsset: SampleAsset
    }>
    savedPaths: string[]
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

function createConcurrencyLimitedRunner(limit: number) {
    const queue: Array<() => void> = []
    let activeCount = 0

    const runNext = () => {
        while (activeCount < limit && queue.length > 0) {
            const task = queue.shift()
            if (!task) {
                continue
            }

            activeCount += 1
            task()
        }
    }

    return async function runWithLimit<T>(task: () => Promise<T>) {
        return await new Promise<T>((resolve, reject) => {
            queue.push(() => {
                void task()
                    .then(resolve)
                    .catch(reject)
                    .finally(() => {
                        activeCount = Math.max(0, activeCount - 1)
                        runNext()
                    })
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

    // Only the "ask" key mode can raise a project-key prompt mid-batch, so that
    // is the single case that has to stay serialized.
    if (
        config.download_mode === "fit_loops" &&
        config.loop_fit_key_mode === "ask"
    ) {
        return 1
    }

    return normalizedConcurrency
}

function scheduleSampleSaveJobs(
    sampleAssets: SampleAsset[],
    options: {
        onProgress?: (progress: SaveAndInsertSamplesProgress) => void
        saveConcurrency?: number
    } = {},
) {
    const runSave = createConcurrencyLimitedRunner(
        resolveBatchSaveConcurrency(options.saveConcurrency),
    )
    let completedSaveCount = 0

    return sampleAssets.map((sampleAsset) =>
        runSave(async (): Promise<ScheduledSampleSaveResult> => {
            try {
                const absolutePath = await saveSample(sampleAsset)
                return {
                    absolutePath,
                    error: null,
                    sampleAsset,
                }
            } catch (error) {
                return {
                    absolutePath: null,
                    error: normalizeUnknownError(error),
                    sampleAsset,
                }
            } finally {
                completedSaveCount += 1
                options.onProgress?.({
                    current: completedSaveCount,
                    phase: "saving",
                    sampleAsset,
                    total: sampleAssets.length,
                })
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

async function ensureFileDirectoryExists(filePath: string) {
    const separator = sep()
    const dirs = filePath.split(separator).slice(0, -1)
    let currentPath = ""

    for (const dir of dirs) {
        currentPath += dir + separator
        if (!(await exists(currentPath))) {
            await mkdir(currentPath)
        }
    }
}

async function ensureProjectMediaFileRegistered(absolutePath: string) {
    if (!getReaperApi()?.RegisterProjectMediaFile) {
        return
    }

    try {
        const registered = await registerProjectMediaFile(absolutePath)
        if (!registered) {
            console.warn(
                "REAPER did not register the saved project media file",
                absolutePath,
            )
        }
    } catch (error) {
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

export async function absoluteSamplePath(sampleAsset: SampleAsset) {
    if (!config.samples_dir) {
        throw new Error("Samples directory is not set")
    }

    if (!isSamplesDirValid()) {
        throw new Error("Samples directory is invalid")
    }

    return await join(
        config.samples_dir,
        buildSampleRelativePath(getSamplePack(sampleAsset), sampleAsset),
    )
}

async function absoluteSampleVariantPath(sampleAsset: SampleAsset, suffix = "") {
    if (!config.samples_dir) {
        throw new Error("Samples directory is not set")
    }

    if (!isSamplesDirValid()) {
        throw new Error("Samples directory is invalid")
    }

    return await join(
        config.samples_dir,
        buildSampleRelativePath(getSamplePack(sampleAsset), sampleAsset, suffix),
    )
}

async function decodePreviewToChannels(sampleAsset: SampleAsset) {
    const blobURL = await getDescrambledSampleURL(sampleAsset)
    return await decodeSamplePreview(blobURL, sampleAsset)
}

export async function saveSample(sampleAsset: SampleAsset) {
    const renderPlan = await buildLoopFitRenderPlan(sampleAsset)
    const saveKey = `${sampleAsset.uuid}:${renderPlan.suffix || "basic"}`
    const existingSave = inFlightSavedSamples.get(saveKey)
    if (existingSave) {
        return await existingSave
    }

    const nextSave = (async () => {
        const absolutePath = await absoluteSampleVariantPath(
            sampleAsset,
            renderPlan.suffix,
        )

        if (!absolutePath) {
            throw new Error("Invalid sample path")
        }

        if (await exists(absolutePath)) {
            console.log("Sample already exists at", absolutePath)
            await ensureProjectMediaFileRegistered(absolutePath)
            return absolutePath
        }

        const decoded = await decodePreviewToChannels(sampleAsset)
        const renderedChannels = renderPlannedLoopFitAudio(decoded, renderPlan)

        const wavData = new Uint8Array(
            encode(renderedChannels as readonly ArrayBuffer[], {
                bitDepth: 16,
                sampleRate: decoded.sampleRate,
            }),
        )

        console.log("Sample converted, saving at", absolutePath)

        await ensureFileDirectoryExists(absolutePath)

        const file = await create(absolutePath)
        try {
            await file.write(wavData)
        } finally {
            await closeFileSafely(file)
        }
        await ensureProjectMediaFileRegistered(absolutePath)

        console.log("Sample saved successfully")

        return absolutePath
    })()

    inFlightSavedSamples.set(saveKey, nextSave)

    try {
        return await nextSave
    } finally {
        inFlightSavedSamples.delete(saveKey)
    }
}

export async function saveSamples(
    sampleAssets: SampleAsset[],
    options: {
        saveConcurrency?: number
    } = {},
): Promise<SaveSamplesResult> {
    const savedPaths: string[] = []
    const failedSamples: SaveSamplesResult["failedSamples"] = []
    const uniqueSampleAssets = dedupeSampleAssets(sampleAssets)
    const scheduledSaveJobs = scheduleSampleSaveJobs(uniqueSampleAssets, {
        saveConcurrency: options.saveConcurrency,
    })
    const saveResults = await Promise.all(scheduledSaveJobs)

    for (const [index, saveResult] of saveResults.entries()) {
        const sampleAsset = uniqueSampleAssets[index]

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
    }
}

export async function saveAndInsertSamples(
    sampleAssets: SampleAsset[],
    options: {
        insertTarget?: SplicerrInsertTarget | null
        onProgress?: (progress: SaveAndInsertSamplesProgress) => void
        saveConcurrency?: number
    } = {},
): Promise<SaveAndInsertSamplesResult> {
    const insertedPaths: string[] = []
    const failedSamples: SaveAndInsertSamplesResult["failedSamples"] = []
    const uniqueSampleAssets = dedupeSampleAssets(sampleAssets)
    const scheduledSaveJobs = scheduleSampleSaveJobs(uniqueSampleAssets, {
        onProgress: options.onProgress,
        saveConcurrency: options.saveConcurrency,
    })

    if (options.insertTarget) {
        const targetPrepared = await prepareInsertTarget(options.insertTarget)
        if (!targetPrepared) {
            throw new Error(
                "Failed to prepare the queued REAPER track and cursor target.",
            )
        }
    }

    for (const [index, sampleAsset] of uniqueSampleAssets.entries()) {
        const saveResult = await scheduledSaveJobs[index]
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
            options.onProgress?.({
                current: index + 1,
                phase: "inserting",
                sampleAsset,
                total: uniqueSampleAssets.length,
            })

            const inserted = await insertMediaFile(saveResult.absolutePath)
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
