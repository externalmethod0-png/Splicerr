import type { SampleAsset } from "$lib/splice/types"
import { join, sep } from "@tauri-apps/api/path"
import { create, exists, mkdir } from "@tauri-apps/plugin-fs"
import { fetch } from "@tauri-apps/plugin-http"
import { Buffer } from "buffer"
import { encode } from "node-wav"

import { config, isSamplesDirValid } from "$lib/shared/config.svelte"
import { getDescrambledSampleURL } from "./store.svelte"
import {
    getReaperApi,
    insertMediaFile,
    registerProjectMediaFile,
} from "../../shims/native-bridge"
import {
    buildLoopFitRenderPlan,
    renderLoopFitAudio,
} from "./loop-fit.svelte"

globalThis.Buffer = Buffer // node-wav expects a global Buffer when running through Vite

const inFlightSavedSamples = new Map<string, Promise<string>>()

const sanitizePath = (path: string) =>
    path.replace(/[^a-zA-Z0-9#_./-]/g, "_")

function getSamplePack(sampleAsset: SampleAsset) {
    const pack = sampleAsset.parents.items[0]
    if (!pack) {
        throw new Error("Sample asset is missing pack metadata")
    }

    return pack
}

const sampleAssetPath = (sampleAsset: SampleAsset, suffix = "") => {
    const sourcePath = `${getSamplePack(sampleAsset).name}/${sampleAsset.name}`
    if (!suffix) {
        return sanitizePath(sourcePath)
    }

    const lastDotIndex = sourcePath.lastIndexOf(".")
    if (lastDotIndex === -1) {
        return sanitizePath(`${sourcePath}${suffix}`)
    }

    return sanitizePath(
        `${sourcePath.slice(0, lastDotIndex)}${suffix}${sourcePath.slice(lastDotIndex)}`,
    )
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

async function closeAudioContextSafely(audioContext: AudioContext) {
    try {
        await audioContext.close()
    } catch (error) {
        console.warn("Failed to close AudioContext cleanly", error)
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

    return await join(config.samples_dir, sampleAssetPath(sampleAsset))
}

async function absoluteSampleVariantPath(sampleAsset: SampleAsset, suffix = "") {
    if (!config.samples_dir) {
        throw new Error("Samples directory is not set")
    }

    if (!isSamplesDirValid()) {
        throw new Error("Samples directory is invalid")
    }

    return await join(config.samples_dir, sampleAssetPath(sampleAsset, suffix))
}

async function decodePreviewToChannels(sampleAsset: SampleAsset) {
    const blobURL = await getDescrambledSampleURL(sampleAsset)
    const response = await fetch(blobURL)
    if (!response.ok) {
        throw new Error(
            `Sample preview request failed with status ${response.status}`,
        )
    }

    const blob = await response.blob()
    const buffer = await blob.arrayBuffer()
    const audioContext = new AudioContext()

    try {
        const samples = await audioContext.decodeAudioData(buffer)
        const channels: Float32Array[] = []

        for (let i = 0; i < samples.numberOfChannels; i++) {
            const channel = samples.getChannelData(i)
            const trimSamples = config.cut_mp3_delay
                ? Math.floor(samples.sampleRate * 0.012)
                : 0
            const start = trimSamples
            const end =
                (sampleAsset.duration / 1000) * samples.sampleRate + start
            const safeEnd = Math.min(end, channel.length)

            channels.push(channel.slice(start, safeEnd))
        }

        return {
            channels,
            sampleRate: samples.sampleRate,
        }
    } finally {
        await closeAudioContextSafely(audioContext)
    }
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
        const renderedChannels =
            renderPlan.mode === "fit_loops"
                ? renderLoopFitAudio(
                      decoded.channels,
                      renderPlan.tempoRatio,
                      renderPlan.pitchSemitones,
                  )
                : decoded.channels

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
    const packDir = sanitizePath(pack.name)
    return await join(config.samples_dir, packDir, "cover.jpg")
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
