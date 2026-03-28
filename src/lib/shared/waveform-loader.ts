import pako from "pako"

import { httpRequest } from "../../shims/native-bridge"

const MAX_CONCURRENT_WAVEFORM_LOADS = 4

const waveformCache = new Map<string, number[]>()
const inFlightWaveforms = new Map<string, Promise<number[]>>()
const queuedWaveformLoads: Array<() => void> = []

let activeWaveformLoads = 0

function finishQueuedWaveformLoad() {
    activeWaveformLoads = Math.max(0, activeWaveformLoads - 1)
    pumpWaveformQueue()
}

function pumpWaveformQueue() {
    while (
        activeWaveformLoads < MAX_CONCURRENT_WAVEFORM_LOADS &&
        queuedWaveformLoads.length > 0
    ) {
        const nextLoad = queuedWaveformLoads.shift()
        if (!nextLoad) {
            break
        }

        activeWaveformLoads += 1
        nextLoad()
    }
}

function enqueueWaveformLoad<T>(task: () => Promise<T>) {
    return new Promise<T>((resolve, reject) => {
        queuedWaveformLoads.push(() => {
            void task()
                .then(resolve)
                .catch(reject)
                .finally(finishQueuedWaveformLoad)
        })

        pumpWaveformQueue()
    })
}

function normalizeWaveformData(json: unknown) {
    if (!Array.isArray(json)) {
        throw new Error("Waveform payload is not an array")
    }

    return json
        .map((value) =>
            typeof value === "number" && Number.isFinite(value) ? value : 0,
        )
        .slice(0, 2000)
}

async function fetchWaveformData(src: string) {
    const response = await httpRequest(src)
    if (!response.ok) {
        throw new Error(
            `Waveform request failed with status ${response.status}`,
        )
    }

    let waveform: number[]

    if (response.headers.get("content-encoding") == "gzip") {
        const inflated = pako.inflate(
            new Uint8Array(await response.arrayBuffer()),
            { to: "string" },
        )
        waveform = normalizeWaveformData(JSON.parse(inflated))
    } else {
        waveform = normalizeWaveformData(await response.json())
    }

    waveformCache.set(src, waveform)
    return waveform
}

export async function loadWaveformData(src: string) {
    const normalizedSrc = src.trim()
    if (!normalizedSrc) {
        throw new Error("Waveform source URL is empty")
    }

    const cachedWaveform = waveformCache.get(normalizedSrc)
    if (cachedWaveform) {
        return cachedWaveform
    }

    const existingLoad = inFlightWaveforms.get(normalizedSrc)
    if (existingLoad) {
        return existingLoad
    }

    const nextLoad = enqueueWaveformLoad(() => fetchWaveformData(normalizedSrc))
    inFlightWaveforms.set(normalizedSrc, nextLoad)

    try {
        return await nextLoad
    } finally {
        inFlightWaveforms.delete(normalizedSrc)
    }
}
