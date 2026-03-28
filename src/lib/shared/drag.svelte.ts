import { startDrag } from "@crabnebula/tauri-plugin-drag"

import type { SampleAsset } from "$lib/splice/types"

import { saveSample } from "./files.svelte"
import { loading } from "./loading.svelte"

export async function startSampleAssetDrag(sampleAsset: SampleAsset) {
    console.log("Dragging", sampleAsset.name)

    try {
        loading.setCursor(true)
        const path = await saveSample(sampleAsset)

        const started = await startDrag({ item: [path] })
        if (!started) {
            throw new Error("Native drag bridge rejected the drag request")
        }

        return true
    } catch (error) {
        console.error("Error dragging sample", error)
        return false
    } finally {
        loading.setCursor(false)
    }
}

export async function handleSampleDrag(
    event: DragEvent,
    sampleAsset: SampleAsset,
) {
    event.preventDefault()
    await startSampleAssetDrag(sampleAsset)
}
