import { saveAndInsertSample, saveSample } from "./files.svelte"
import { dataStore } from "./store.svelte"
import { globalAudio } from "./audio.svelte"
import { startSampleAssetDrag } from "./drag.svelte"

function findSampleAsset(sampleId: string) {
    if (globalAudio.currentAsset?.uuid === sampleId) {
        return globalAudio.currentAsset
    }

    return dataStore.sampleAssets.find((sampleAsset) => sampleAsset.uuid === sampleId)
}

const frontendRuntime = {
    async insertSampleIntoProject(sampleId: string) {
        const sampleAsset = findSampleAsset(sampleId)
        if (!sampleAsset) {
            return false
        }

        try {
            await saveAndInsertSample(sampleAsset)
            return true
        } catch (error) {
            console.error("Failed to insert sample into project", error)
            return false
        }
    },
    async previewSample(sampleId: string) {
        const sampleAsset = findSampleAsset(sampleId)
        if (!sampleAsset || !globalAudio.ref) {
            return false
        }

        try {
            await globalAudio.playSampleAsset(sampleAsset)
            return true
        } catch (error) {
            console.error("Failed to preview sample", error)
            return false
        }
    },
    async saveSampleToProjectMedia(sampleId: string) {
        const sampleAsset = findSampleAsset(sampleId)
        if (!sampleAsset) {
            return ""
        }

        try {
            return await saveSample(sampleAsset)
        } catch (error) {
            console.error("Failed to save sample to project media", error)
            return ""
        }
    },
    async startSampleDrag(sampleId: string) {
        const sampleAsset = findSampleAsset(sampleId)
        if (!sampleAsset) {
            return false
        }

        try {
            return await startSampleAssetDrag(sampleAsset)
        } catch (error) {
            console.error("Failed to start sample drag", error)
            return false
        }
    },
    async stopSamplePreview() {
        try {
            await globalAudio.pause()
            return true
        } catch (error) {
            console.error("Failed to stop sample preview", error)
            return false
        }
    },
}

export function installReaSoundsRuntimeBridge() {
    window.ReaSoundsRuntime = frontendRuntime
    return frontendRuntime
}
