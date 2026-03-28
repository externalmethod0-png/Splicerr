import type { SampleAsset } from "$lib/splice/types"

import { config } from "$lib/shared/config.svelte"
import { decodeSamplePreview } from "$lib/shared/preview-audio"

import {
    dataStore,
    freeDescrambledSample,
    getDescrambledSampleURL,
} from "$lib/shared/store.svelte"

type DecodedPreviewData = Awaited<ReturnType<typeof decodeSamplePreview>>

interface WindowWithWebkitAudio extends Window {
    webkitAudioContext?: typeof AudioContext
}

let prevVolume = 0.8

const decodedPreviewCache = new Map<string, DecodedPreviewData>()
const inFlightDecodedPreviews = new Map<string, Promise<DecodedPreviewData>>()

function getAudioContextConstructor() {
    const audioWindow = window as WindowWithWebkitAudio
    return window.AudioContext ?? audioWindow.webkitAudioContext ?? null
}

function clampPreviewTime(
    timeSeconds: number,
    durationSeconds: number,
    shouldLoop: boolean,
) {
    if (!Number.isFinite(durationSeconds) || durationSeconds <= 0) {
        return 0
    }

    const normalizedTime = Math.max(0, timeSeconds)
    if (!shouldLoop) {
        return Math.min(normalizedTime, durationSeconds)
    }

    return normalizedTime % durationSeconds
}

function clampPlayableStartTime(
    timeSeconds: number,
    durationSeconds: number,
    sampleRate: number,
    shouldLoop: boolean,
) {
    const clampedTime = clampPreviewTime(
        timeSeconds,
        durationSeconds,
        shouldLoop,
    )

    if (shouldLoop || durationSeconds <= 0) {
        return clampedTime
    }

    const frameSeconds =
        sampleRate > 0 && Number.isFinite(sampleRate) ? 1 / sampleRate : 0.001
    return Math.min(clampedTime, Math.max(0, durationSeconds - frameSeconds))
}

function isSampleStillVisible(sampleUuid: string) {
    return dataStore.sampleAssets.some((sampleAsset) => sampleAsset.uuid == sampleUuid)
}

function freeDecodedPreview(uuid: string) {
    decodedPreviewCache.delete(uuid)
    inFlightDecodedPreviews.delete(uuid)
}

async function getDecodedPreview(sampleAsset: SampleAsset) {
    const cachedPreview = decodedPreviewCache.get(sampleAsset.uuid)
    if (cachedPreview) {
        return cachedPreview
    }

    const existingPreview = inFlightDecodedPreviews.get(sampleAsset.uuid)
    if (existingPreview) {
        return await existingPreview
    }

    const nextPreview = (async () => {
        const descrambledPreviewUrl = await getDescrambledSampleURL(sampleAsset)
        const decodedPreview = await decodeSamplePreview(
            descrambledPreviewUrl,
            sampleAsset,
        )

        decodedPreviewCache.set(sampleAsset.uuid, decodedPreview)
        return decodedPreview
    })().finally(() => {
        inFlightDecodedPreviews.delete(sampleAsset.uuid)
    })

    inFlightDecodedPreviews.set(sampleAsset.uuid, nextPreview)
    return await nextPreview
}

export const globalAudio = $state({
    ref: null as HTMLAudioElement | null,
    currentAsset: null as SampleAsset | null,
    paused: true,
    currentTime: 0,
    duration: 0,
    loading: false,
    requestId: 0,
    volume: 0.8,
    audioContext: null as AudioContext | null,
    gainNode: null as GainNode | null,
    sourceNode: null as AudioBufferSourceNode | null,
    playbackOffset: 0,
    playbackStartedAt: 0,
    progressFrameId: 0,
    shouldLoop: false,
    progress() {
        return this.duration > 0 ? this.currentTime / this.duration : 0
    },
    async ensurePreviewContextUnlocked() {
        const AudioContextConstructor = getAudioContextConstructor()
        if (!AudioContextConstructor) {
            throw new Error("AudioContext is not available in this runtime")
        }

        if (!this.audioContext) {
            this.audioContext = new AudioContextConstructor()
        }

        if (this.audioContext.state == "suspended") {
            await this.audioContext.resume()
        }

        if (!this.gainNode) {
            this.gainNode = this.audioContext.createGain()
            this.gainNode.connect(this.audioContext.destination)
        }

        this.applyVolume()
        return this.audioContext
    },
    getLiveCurrentTime() {
        if (!this.audioContext || !this.sourceNode || this.paused) {
            return this.playbackOffset
        }

        const elapsedSeconds = this.audioContext.currentTime - this.playbackStartedAt
        return clampPreviewTime(
            this.playbackOffset + elapsedSeconds,
            this.duration,
            this.shouldLoop,
        )
    },
    cancelProgressLoop() {
        if (this.progressFrameId) {
            window.cancelAnimationFrame(this.progressFrameId)
            this.progressFrameId = 0
        }
    },
    startProgressLoop() {
        this.cancelProgressLoop()

        const tick = () => {
            if (!this.sourceNode || this.paused) {
                this.progressFrameId = 0
                return
            }

            this.currentTime = this.getLiveCurrentTime()
            this.progressFrameId = window.requestAnimationFrame(tick)
        }

        this.progressFrameId = window.requestAnimationFrame(tick)
    },
    stopSource(rememberPosition = true) {
        this.cancelProgressLoop()

        if (rememberPosition) {
            this.playbackOffset = this.getLiveCurrentTime()
            this.currentTime = this.playbackOffset
        }

        const currentSource = this.sourceNode
        this.sourceNode = null

        if (!currentSource) {
            return
        }

        currentSource.onended = null

        try {
            currentSource.stop()
        } catch (error) {
            console.warn("Failed to stop preview source cleanly", error)
        }

        try {
            currentSource.disconnect()
        } catch (error) {
            console.warn("Failed to disconnect preview source cleanly", error)
        }
    },
    applyVolume() {
        if (!this.gainNode || !this.audioContext) {
            return
        }

        this.gainNode.gain.setValueAtTime(
            this.volume,
            this.audioContext.currentTime,
        )
    },
    setVolume(nextVolume: number) {
        this.volume = Math.min(1, Math.max(0, nextVolume))
        this.applyVolume()
    },
    async pause() {
        if (!this.currentAsset) {
            return
        }

        this.stopSource(true)
        this.paused = true
    },
    async resume() {
        if (!this.currentAsset) {
            return
        }

        const resumeFrom =
            !this.shouldLoop && this.duration > 0 && this.currentTime >= this.duration
                ? 0
                : this.currentTime

        await this.playSampleAsset(this.currentAsset, resumeFrom)
    },
    async seek(nextTime: number) {
        const clampedTime = clampPreviewTime(
            nextTime,
            this.duration,
            this.shouldLoop,
        )

        if (!this.currentAsset) {
            this.currentTime = clampedTime
            this.playbackOffset = clampedTime
            return
        }

        if (this.paused) {
            this.currentTime = clampedTime
            this.playbackOffset = clampedTime
            return
        }

        await this.playSampleAsset(this.currentAsset, clampedTime)
    },
    async togglePlay() {
        if (!this.currentAsset) {
            return
        }

        if (this.paused) {
            await this.resume()
            return
        }

        await this.pause()
    },
    toggleMute() {
        if (this.volume > 0) {
            prevVolume = this.volume
            this.setVolume(0)
        } else {
            this.setVolume(prevVolume)
        }
    },
    async selectSampleAsset(sampleAsset: SampleAsset, play = true) {
        if (this.currentAsset?.uuid != sampleAsset.uuid) {
            const previousAsset = this.currentAsset

            this.stopSource(false)
            this.paused = true
            this.currentTime = 0
            this.duration = 0
            this.playbackOffset = 0
            this.shouldLoop = false
            this.currentAsset = sampleAsset

            if (previousAsset && !isSampleStillVisible(previousAsset.uuid)) {
                freeDescrambledSample(previousAsset.uuid)
                freeDecodedPreview(previousAsset.uuid)
            }
        }

        if (play) {
            await this.playSampleAsset(sampleAsset)
        }
    },
    async playSampleAsset(sampleAsset: SampleAsset, from = 0) {
        const requestId = ++this.requestId
        this.loading = true

        try {
            await this.ensurePreviewContextUnlocked()

            if (this.currentAsset?.uuid != sampleAsset.uuid) {
                const previousAsset = this.currentAsset
                this.stopSource(false)
                this.currentAsset = sampleAsset
                this.currentTime = 0
                this.duration = 0
                this.playbackOffset = 0
                this.shouldLoop = false

                if (previousAsset && !isSampleStillVisible(previousAsset.uuid)) {
                    freeDescrambledSample(previousAsset.uuid)
                    freeDecodedPreview(previousAsset.uuid)
                }
            }

            const decodedPreview = await getDecodedPreview(sampleAsset)

            if (
                requestId != this.requestId ||
                this.currentAsset?.uuid != sampleAsset.uuid
            ) {
                return
            }

            const audioContext = await this.ensurePreviewContextUnlocked()
            const channelLength = decodedPreview.channels[0]?.length ?? 1
            const buffer = audioContext.createBuffer(
                Math.max(1, decodedPreview.channels.length),
                Math.max(1, channelLength),
                decodedPreview.sampleRate,
            )

            decodedPreview.channels.forEach((channel, index) => {
                buffer.copyToChannel(channel, index)
            })

            const durationSeconds =
                buffer.duration > 0 ? buffer.duration : sampleAsset.duration / 1000
            const shouldLoop =
                sampleAsset.asset_category_slug == "loop" && config.repeat_audio
            const startTimeSeconds = clampPlayableStartTime(
                from,
                durationSeconds,
                decodedPreview.sampleRate,
                shouldLoop,
            )

            this.stopSource(false)
            this.duration = durationSeconds
            this.currentTime = startTimeSeconds
            this.playbackOffset = startTimeSeconds
            this.shouldLoop = shouldLoop

            const nextSource = audioContext.createBufferSource()
            nextSource.buffer = buffer
            nextSource.loop = shouldLoop
            nextSource.connect(this.gainNode!)
            this.sourceNode = nextSource
            this.playbackStartedAt = audioContext.currentTime
            this.paused = false

            nextSource.onended = () => {
                if (this.sourceNode !== nextSource) {
                    return
                }

                this.sourceNode = null
                this.cancelProgressLoop()

                if (this.shouldLoop) {
                    return
                }

                this.paused = true
                this.currentTime = this.duration
                this.playbackOffset = this.duration
            }

            nextSource.start(0, startTimeSeconds)
            this.startProgressLoop()
        } finally {
            if (requestId == this.requestId) {
                this.loading = false
            }
        }
    },
})
