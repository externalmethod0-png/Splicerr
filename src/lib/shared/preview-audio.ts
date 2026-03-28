import { Buffer } from "buffer"
import { encode } from "node-wav"
import { fetch } from "@tauri-apps/plugin-http"

import type { SampleAsset } from "$lib/splice/types"

import { config } from "./config.svelte"

globalThis.Buffer ??= Buffer

async function closeAudioContextSafely(audioContext: AudioContext) {
    try {
        await audioContext.close()
    } catch (error) {
        console.warn("Failed to close AudioContext cleanly", error)
    }
}

function trimDecodedSample(
    decodedSample: AudioBuffer,
    sampleAsset: SampleAsset,
) {
    const trimSamples = config.cut_mp3_delay
        ? Math.floor(decodedSample.sampleRate * 0.012)
        : 0
    const requestedSamples = Math.max(
        0,
        Math.floor((sampleAsset.duration / 1000) * decodedSample.sampleRate),
    )
    const start = Math.min(trimSamples, decodedSample.length)
    const end =
        requestedSamples > 0
            ? Math.min(start + requestedSamples, decodedSample.length)
            : decodedSample.length

    const channels: Float32Array[] = []

    for (let index = 0; index < decodedSample.numberOfChannels; index += 1) {
        const channelData = decodedSample.getChannelData(index)
        channels.push(channelData.slice(start, end))
    }

    return {
        channels,
        sampleRate: decodedSample.sampleRate,
    }
}

export async function decodeSamplePreview(
    previewBlobUrl: string,
    sampleAsset: SampleAsset,
) {
    const response = await fetch(previewBlobUrl)
    if (!response.ok) {
        throw new Error(
            `Sample preview request failed with status ${response.status}`,
        )
    }

    const previewBuffer = await response.arrayBuffer()
    const audioContext = new AudioContext()

    try {
        const decodedSample = await audioContext.decodeAudioData(
            previewBuffer.slice(0),
        )

        return trimDecodedSample(decodedSample, sampleAsset)
    } finally {
        await closeAudioContextSafely(audioContext)
    }
}

export async function createPlayablePreviewBlobURL(
    previewBlobUrl: string,
    sampleAsset: SampleAsset,
) {
    const decoded = await decodeSamplePreview(previewBlobUrl, sampleAsset)
    const wavData = new Uint8Array(
        encode(decoded.channels as unknown as readonly ArrayBuffer[], {
            bitDepth: 16,
            sampleRate: decoded.sampleRate,
        }),
    )

    return window.URL.createObjectURL(
        new Blob([wavData], {
            type: "audio/wav",
        }),
    )
}
