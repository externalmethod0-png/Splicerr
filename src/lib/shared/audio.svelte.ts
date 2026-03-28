import type { SampleAsset } from "$lib/splice/types"

import { config } from "$lib/shared/config.svelte"

import {
    dataStore,
    freeDescrambledSample,
    getDescrambledSampleURL,
} from "$lib/shared/store.svelte"

let prevVolume = 0.8

function waitForAudioPlaybackReady(audio: HTMLAudioElement) {
    if (audio.readyState >= HTMLMediaElement.HAVE_CURRENT_DATA) {
        return Promise.resolve()
    }

    return new Promise<void>((resolve, reject) => {
        const cleanup = () => {
            audio.removeEventListener("canplay", handleCanPlay)
            audio.removeEventListener("loadedmetadata", handleCanPlay)
            audio.removeEventListener("error", handleError)
        }

        const handleCanPlay = () => {
            cleanup()
            resolve()
        }

        const handleError = () => {
            cleanup()
            reject(new Error("Audio element failed to load the preview"))
        }

        audio.addEventListener("canplay", handleCanPlay, { once: true })
        audio.addEventListener("loadedmetadata", handleCanPlay, {
            once: true,
        })
        audio.addEventListener("error", handleError, { once: true })
    })
}

export const globalAudio = $state({
    ref: null! as HTMLAudioElement,
    currentAsset: null as SampleAsset | null,
    paused: true,
    currentTime: 0,
    duration: 0,
    loading: false,
    requestId: 0,
    volume: 0.8,
    progress() {
        return this.duration > 0 ? this.currentTime / this.duration : 0
    },
    async pause() {
        if (!this.ref) {
            return
        }

        this.ref.pause()
        this.paused = true
    },
    async resume() {
        if (!this.currentAsset || !this.ref) {
            return
        }

        if (!this.ref.src) {
            await this.playSampleAsset(this.currentAsset, this.currentTime)
            return
        }

        await this.ref.play()
    },
    async togglePlay() {
        if (!this.currentAsset) {
            return
        }

        if (!this.ref?.src || this.ref.paused) {
            await this.resume()
            return
        }

        await this.pause()
    },
    toggleMute() {
        if (this.volume > 0) {
            prevVolume = this.volume
            this.volume = 0
        } else {
            this.volume = prevVolume
        }
    },
    async selectSampleAsset(sampleAsset: SampleAsset, play = true) {
        if (this.currentAsset?.uuid != sampleAsset.uuid) {
            if (this.ref) {
                this.ref.pause()
                this.ref.src = ""
            }

            this.paused = true
            this.currentTime = 0

            if (
                this.currentAsset &&
                !dataStore.sampleAssets.some(
                    (other) => this.currentAsset?.uuid == other.uuid,
                )
            ) {
                freeDescrambledSample(this.currentAsset.uuid)
            }

            this.currentAsset = sampleAsset
        }

        if (play) {
            await this.playSampleAsset(sampleAsset)
        }
    },
    async playSampleAsset(sampleAsset: SampleAsset, from = 0) {
        if (!this.ref) {
            this.currentAsset = sampleAsset
            this.paused = true
            this.currentTime = 0
            return
        }

        const requestId = ++this.requestId
        this.loading = true

        try {
            if (this.currentAsset?.uuid == sampleAsset.uuid && this.ref?.src) {
                this.ref.loop =
                    sampleAsset.asset_category_slug == "loop" &&
                    config.repeat_audio
                await waitForAudioPlaybackReady(this.ref)

                if (requestId != this.requestId) {
                    return
                }

                this.ref.currentTime = from
                await this.ref.play()
                return
            }

            this.ref.pause()
            this.ref.removeAttribute("src")
            this.ref.load()
            this.currentTime = 0

            if (
                this.currentAsset &&
                !dataStore.sampleAssets.some(
                    (other) => this.currentAsset?.uuid == other.uuid,
                )
            ) {
                freeDescrambledSample(this.currentAsset.uuid)
            }

            this.currentAsset = sampleAsset
            const descrambledSampleUrl =
                await getDescrambledSampleURL(sampleAsset)

            if (requestId != this.requestId) {
                return
            }

            this.ref.loop =
                sampleAsset.asset_category_slug == "loop" &&
                config.repeat_audio
            this.ref.src = descrambledSampleUrl
            this.ref.load()

            await waitForAudioPlaybackReady(this.ref)

            if (requestId != this.requestId || this.currentAsset?.uuid != sampleAsset.uuid) {
                return
            }

            this.ref.currentTime = from
            await this.ref.play()
        } finally {
            if (requestId == this.requestId) {
                this.loading = false
            }
        }
    },
})
