<script lang="ts">
    import SampleListEntry from "./sample-list-entry.svelte"
    import SearchInput from "$lib/components/search-input.svelte"
    import { ScrollArea } from "$lib/components/ui/scroll-area"
    import { onMount, tick } from "svelte"
    import { getCurrentWebview } from "@tauri-apps/api/webview"
    import SortSelect from "$lib/components/sort-select.svelte"
    import Search from "lucide-svelte/icons/search"
    import Smile from "lucide-svelte/icons/smile"
    import Ghost from "lucide-svelte/icons/ghost"
    import Shuffle from "lucide-svelte/icons/shuffle"
    import Download from "lucide-svelte/icons/download"
    import LoaderCircle from "lucide-svelte/icons/loader-circle"
    import Button from "$lib/components/ui/button/button.svelte"
    import Input from "$lib/components/ui/input/input.svelte"
    import ProgressLoading from "$lib/components/progress-loading.svelte"
    import Separator from "$lib/components/ui/separator/separator.svelte"
    import SortHeader from "$lib/components/sort-header.svelte"
    import ChevronDown from "lucide-svelte/icons/chevron-down"
    import { Checkbox } from "$lib/components/ui/checkbox"
    import { cn } from "$lib/utils"
    import AssetCategorySelect from "$lib/components/asset-category-select.svelte"
    import BpmSelect from "$lib/components/bpm-select.svelte"
    import AudioPlayer from "$lib/components/audio-player.svelte"
    import TagBadge from "$lib/components/tag-badge.svelte"
    import { globalAudio } from "$lib/shared/audio.svelte"
    import {
        config,
        isSamplesDirValid,
        loadConfig,
        settingsDialog,
    } from "$lib/shared/config.svelte"
    import type { AssetSortType } from "$lib/splice/types"
    import type { AssetQuerySnapshot } from "$lib/shared/store.svelte"
    import type { SplicerrInsertTarget } from "../types/reaper-bridge"
    import { loading } from "$lib/shared/loading.svelte"
    import { installSplicerrRuntimeBridge } from "$lib/shared/splicerr-runtime-bridge"
    import { installSplicerrTestApi } from "$lib/shared/splicerr-test-api"
    import {
        dataStore,
        storeCallbacks,
        queryStore,
        fetchAssets,
        createAssetQuerySnapshot,
        collectSampleAssetsForQuery,
        DEFAULT_SORT,
        randomSeed,
    } from "$lib/shared/store.svelte"
    import { shouldForceDescendingOrder } from "$lib/shared/release-logic"
    import SettingsDialog from "$lib/components/settings-dialog.svelte"
    import { saveAndInsertSamples, saveSamples } from "$lib/shared/files.svelte"
    import KeySelect from "$lib/components/key-select.svelte"
    import {
        captureInsertTarget,
        waitForReaperApiAvailability,
    } from "../shims/native-bridge"
    import { batchDownloadsEnabled } from "$lib/shared/feature-flags"
    import { loopFitStatus } from "$lib/shared/loop-fit.svelte"

    const DEFAULT_SCALE = 0.8
    const DEFAULT_BULK_IMPORT_COUNT = 1500
    const MAX_BULK_IMPORT_COUNT = 5000

    type QueueEntryStatus = "done" | "failed" | "queued" | "running"

    interface ImportQueueEntry {
        count: number
        error: string
        id: string
        insertTarget: SplicerrInsertTarget
        insertedCount: number
        querySnapshot: AssetQuerySnapshot
        resolvedCount: number | null
        status: QueueEntryStatus
        statusDetail: string
        summary: string
        title: string
    }

    let bridgeReady = $state(false)

    // TODO: Taxonomy comboboxes (maybe just pass all tags to each)
    // const instrumentTags = $derived(() =>
    //     dataStore.tag_summary.filter(
    //         (entry) => entry.tag.taxonomy.name == "Instrument"
    //     )
    // )

    // const genreTags = $derived(() =>
    //     dataStore.tag_summary.filter(
    //         (entry) => entry.tag.taxonomy.name == "Genre"
    //     )
    // )

    $effect(() => {
        if (shouldForceDescendingOrder(queryStore.sort)) {
            queryStore.order = "DESC"
        }
    })

    storeCallbacks.onbeforedataupdate = () => {
        viewportRef.scrollTo({ top: 0, behavior: "smooth" })
    }

    storeCallbacks.onbeforetagsupdate = () => {
        tagsDrawerRef.style.height = `${tagsContainerRef.offsetHeight}px`
    }

    let expandTags = $state(false)

    let viewportRef = $state<HTMLElement>(null!)
    let tagsContainerRef = $state<HTMLElement>(null!)
    let tagsDrawerRef = $state<HTMLElement>(null!)
    let searchInputRef = $state<HTMLInputElement>(null!)
    let downloadSelectedSampleIds = $state<string[]>([])
    let batchDownloadMessage = $state("")
    let batchDownloadError = $state("")
    let batchDownloading = $state(false)
    let bulkImportCountInput = $state(DEFAULT_BULK_IMPORT_COUNT.toString())
    let bulkImportError = $state("")
    let bulkImportStatus = $state("")
    let bulkImporting = $state(false)
    let importQueue = $state<ImportQueueEntry[]>([])
    let queueBusy = $state(false)
    let queueError = $state("")
    let queueMessage = $state("")

    const selectedSampleIndex = $derived(
        dataStore.sampleAssets.findIndex(
            (sampleAsset) => sampleAsset.uuid == globalAudio.currentAsset?.uuid
        )
    )

    const selectedDownloadSamples = $derived(
        dataStore.sampleAssets.filter((sampleAsset) =>
            downloadSelectedSampleIds.includes(sampleAsset.uuid),
        ),
    )

    const downloadsBusy = $derived(
        batchDownloading || bulkImporting || queueBusy,
    )

    const allVisibleDownloadSelected = $derived(
        dataStore.sampleAssets.length > 0 &&
            dataStore.sampleAssets.every((sampleAsset) =>
                downloadSelectedSampleIds.includes(sampleAsset.uuid),
            ),
    )

    const someVisibleDownloadSelected = $derived(
        dataStore.sampleAssets.some((sampleAsset) =>
            downloadSelectedSampleIds.includes(sampleAsset.uuid),
        ),
    )

    $effect(() => {
        if (!bridgeReady) {
            return
        }

        void getCurrentWebview().setZoom(config.ui_scale * DEFAULT_SCALE)
    })

    $effect(() => {
        const visibleSampleIds = new Set(
            dataStore.sampleAssets.map((sampleAsset) => sampleAsset.uuid),
        )
        const nextSelectedSampleIds = downloadSelectedSampleIds.filter(
            (sampleId) => visibleSampleIds.has(sampleId),
        )

        if (nextSelectedSampleIds.length !== downloadSelectedSampleIds.length) {
            downloadSelectedSampleIds = nextSelectedSampleIds
        }
    })

    const updateSort = (newSort: AssetSortType) => {
        if (queryStore.sort == newSort) {
            if (queryStore.order == "DESC") {
                queryStore.order = "ASC"
            } else {
                queryStore.sort = DEFAULT_SORT
            }
        } else {
            queryStore.sort = newSort
            queryStore.order = "DESC"
        }
        fetchAssets()
    }

    const clearDownloadSelection = () => {
        downloadSelectedSampleIds = []
    }

    const parseBulkImportCount = () => {
        const normalizedCountInput =
            bulkImportCountInput == null
                ? ""
                : String(bulkImportCountInput).trim()
        const parsedCount = Number.parseInt(normalizedCountInput, 10)

        if (!Number.isFinite(parsedCount) || parsedCount < 1) {
            throw new Error("Enter how many matching files to add to the track.")
        }

        return Math.min(parsedCount, MAX_BULK_IMPORT_COUNT)
    }

    const createQueueEntryId = () =>
        `${Date.now()}-${Math.random().toString(36).slice(2, 8)}`

    const basenameWindowsPath = (path: string | null) => {
        if (!path) {
            return ""
        }

        const normalizedPath = path.replaceAll("/", "\\")
        const pathParts = normalizedPath.split("\\").filter(Boolean)
        return pathParts[pathParts.length - 1] ?? normalizedPath
    }

    const formatQueueCursorPosition = (seconds: number) => {
        const totalMilliseconds = Math.max(0, Math.round(seconds * 1000))
        const hours = Math.floor(totalMilliseconds / 3_600_000)
        const minutes = Math.floor((totalMilliseconds % 3_600_000) / 60_000)
        const wholeSeconds = Math.floor((totalMilliseconds % 60_000) / 1000)
        const milliseconds = totalMilliseconds % 1000
        const timeCore =
            hours > 0
                ? `${hours}:${minutes.toString().padStart(2, "0")}:${wholeSeconds.toString().padStart(2, "0")}`
                : `${minutes}:${wholeSeconds.toString().padStart(2, "0")}`

        return `${timeCore}.${milliseconds.toString().padStart(3, "0")}`
    }

    const getSelectedTagLabels = (selectedTagIds: string[]) => {
        const tagLabelsById = new Map(
            dataStore.tag_summary.map((tagSummary) => [
                tagSummary.tag.uuid,
                tagSummary.tag.label,
            ]),
        )

        return selectedTagIds.map(
            (tagId) => tagLabelsById.get(tagId) ?? `tag:${tagId}`,
        )
    }

    const buildQueueEntryTitle = (
        querySnapshot: AssetQuerySnapshot,
        count: number,
        tagLabels: string[],
    ) => {
        const focusLabel =
            querySnapshot.query.trim() ||
            tagLabels.slice(0, 3).join(", ") ||
            querySnapshot.asset_category_slug ||
            "Current filters"

        return `${focusLabel} • ${count} file${count === 1 ? "" : "s"}`
    }

    const buildQueueEntrySummary = (
        querySnapshot: AssetQuerySnapshot,
        tagLabels: string[],
    ) => {
        const summaryParts: string[] = []

        if (querySnapshot.query.trim()) {
            summaryParts.push(`Search: ${querySnapshot.query.trim()}`)
        }

        if (tagLabels.length > 0) {
            const visibleTagLabels = tagLabels.slice(0, 6)
            const hiddenTagCount = tagLabels.length - visibleTagLabels.length
            summaryParts.push(
                `Tags: ${visibleTagLabels.join(", ")}${hiddenTagCount > 0 ? ` +${hiddenTagCount}` : ""}`,
            )
        }

        if (querySnapshot.asset_category_slug) {
            summaryParts.push(`Category: ${querySnapshot.asset_category_slug}`)
        }

        if (querySnapshot.bpm) {
            summaryParts.push(`BPM: ${querySnapshot.bpm}`)
        } else if (
            querySnapshot.min_bpm != null ||
            querySnapshot.max_bpm != null
        ) {
            summaryParts.push(
                `BPM: ${querySnapshot.min_bpm ?? "?"}-${querySnapshot.max_bpm ?? "?"}`,
            )
        }

        if (querySnapshot.key) {
            summaryParts.push(
                `Key: ${querySnapshot.key}${querySnapshot.chord_type ? ` ${querySnapshot.chord_type}` : ""}`,
            )
        }

        summaryParts.push(
            `Sort: ${querySnapshot.sort} ${querySnapshot.order.toLowerCase()}`,
        )

        return summaryParts.join(" | ")
    }

    const describeQueueEntryTarget = (queueEntry: ImportQueueEntry) => {
        const projectName = basenameWindowsPath(queueEntry.insertTarget.projectPath)
        const targetLabel = `Track ${queueEntry.insertTarget.trackIndex}: ${queueEntry.insertTarget.trackName}`
        const positionLabel = formatQueueCursorPosition(
            queueEntry.insertTarget.cursorPosition,
        )

        return projectName
            ? `${targetLabel} at ${positionLabel} in ${projectName}`
            : `${targetLabel} at ${positionLabel}`
    }

    const queueStatusLabel = (status: QueueEntryStatus) => {
        switch (status) {
            case "done":
                return "Done"
            case "failed":
                return "Failed"
            case "running":
                return "Running"
            default:
                return "Queued"
        }
    }

    const removeQueueEntry = (queueEntryId: string) => {
        if (queueBusy) {
            return
        }

        importQueue = importQueue.filter((queueEntry) => queueEntry.id !== queueEntryId)
    }

    const clearImportQueue = () => {
        if (queueBusy) {
            return
        }

        importQueue = []
        queueMessage = ""
        queueError = ""
    }

    const queueCurrentFiltersForTrack = async () => {
        if (downloadsBusy) {
            return
        }

        if (!bridgeReady) {
            queueMessage = ""
            queueError =
                "Queue capture is only available inside the REAPER WebView."
            return
        }

        let requestedCount = 0

        try {
            requestedCount = parseBulkImportCount()
            bulkImportCountInput = requestedCount.toString()
        } catch (error) {
            queueMessage = ""
            queueError =
                error instanceof Error ? error.message : String(error)
            return
        }

        try {
            const querySnapshot = createAssetQuerySnapshot()
            const insertTarget = await captureInsertTarget()

            if (!insertTarget) {
                throw new Error("Queued insert target capture is unavailable.")
            }

            const tagLabels = getSelectedTagLabels(querySnapshot.tags)
            importQueue = [
                ...importQueue,
                {
                    count: requestedCount,
                    error: "",
                    id: createQueueEntryId(),
                    insertTarget,
                    insertedCount: 0,
                    querySnapshot,
                    resolvedCount: null,
                    status: "queued",
                    statusDetail: "Queued and waiting to run.",
                    summary: buildQueueEntrySummary(querySnapshot, tagLabels),
                    title: buildQueueEntryTitle(
                        querySnapshot,
                        requestedCount,
                        tagLabels,
                    ),
                },
            ]
            queueError = ""
            queueMessage = `Queued ${requestedCount} file${requestedCount === 1 ? "" : "s"} for ${insertTarget.trackName}.`
        } catch (error) {
            console.error("Failed to queue the current filters", error)
            queueMessage = ""
            queueError =
                error instanceof Error ? error.message : String(error)
        }
    }

    const runImportQueue = async () => {
        if (downloadsBusy || importQueue.length === 0) {
            return
        }

        if (!bridgeReady) {
            queueMessage = ""
            queueError =
                "Queue playback is only available inside the REAPER WebView."
            return
        }

        if (!isSamplesDirValid()) {
            queueMessage = ""
            queueError =
                "Choose a valid Samples Directory before running the queue."
            settingsDialog.open = true
            return
        }

        const queueEntriesToRun = importQueue.filter(
            (queueEntry) => queueEntry.status === "queued",
        )

        if (queueEntriesToRun.length === 0) {
            queueMessage = "No queued jobs are waiting to run."
            queueError = ""
            return
        }

        queueBusy = true
        queueMessage = ""
        queueError = ""
        loading.setCursor(true)

        let completedEntryCount = 0
        let failedEntryCount = 0

        try {
            for (const [queueIndex, queueEntry] of queueEntriesToRun.entries()) {
                queueEntry.status = "running"
                queueEntry.statusDetail = `Collecting matches for queue item ${queueIndex + 1}/${queueEntriesToRun.length}...`
                queueEntry.error = ""
                queueEntry.insertedCount = 0
                queueEntry.resolvedCount = null
                queueMessage = `Running queue item ${queueIndex + 1}/${queueEntriesToRun.length}: ${queueEntry.title}`

                try {
                    const { items } = await collectSampleAssetsForQuery(
                        queueEntry.querySnapshot,
                        queueEntry.count,
                    )

                    queueEntry.resolvedCount = items.length

                    if (items.length === 0) {
                        throw new Error(
                            "No matching samples were found for this queued job.",
                        )
                    }

                    queueEntry.statusDetail = `Preparing ${items.length} file${items.length === 1 ? "" : "s"} for ${describeQueueEntryTarget(queueEntry)}...`

                    const result = await saveAndInsertSamples(items, {
                        insertTarget: queueEntry.insertTarget,
                        onProgress: ({ current, phase, sampleAsset, total }) => {
                            queueEntry.statusDetail =
                                phase === "saving"
                                    ? `Prepared ${current}/${total}: ${sampleAsset.name}`
                                    : `Inserting ${current}/${total}: ${sampleAsset.name}`
                        },
                    })

                    queueEntry.insertedCount = result.insertedPaths.length

                    if (result.failedSamples.length > 0) {
                        queueEntry.status = "failed"
                        queueEntry.statusDetail =
                            result.insertedPaths.length > 0
                                ? `Inserted ${result.insertedPaths.length} of ${items.length} queued files.`
                                : "No queued files were inserted."
                        queueEntry.error =
                            result.insertedPaths.length > 0
                                ? `${result.failedSamples.length} file${result.failedSamples.length === 1 ? "" : "s"} failed during save or insert.`
                                : `Failed to add any of the ${items.length} queued files to the track.`
                        failedEntryCount += 1
                        continue
                    }

                    queueEntry.status = "done"
                    queueEntry.statusDetail = `Inserted ${result.insertedPaths.length} file${result.insertedPaths.length === 1 ? "" : "s"} for ${describeQueueEntryTarget(queueEntry)}.`
                    completedEntryCount += 1
                } catch (error) {
                    console.error("Queued import item failed", queueEntry.id, error)
                    queueEntry.status = "failed"
                    queueEntry.statusDetail = "Queued import failed."
                    queueEntry.error =
                        error instanceof Error ? error.message : String(error)
                    failedEntryCount += 1
                }
            }

            queueMessage = `Queue finished: ${completedEntryCount} item${completedEntryCount === 1 ? "" : "s"} completed.`
            queueError =
                failedEntryCount > 0
                    ? `${failedEntryCount} queue item${failedEntryCount === 1 ? "" : "s"} failed.`
                    : ""
        } finally {
            queueBusy = false
            loading.setCursor(false)
        }
    }

    const toggleDownloadSelection = (sampleId: string, checked: boolean) => {
        batchDownloadMessage = ""
        batchDownloadError = ""

        if (checked) {
            if (!downloadSelectedSampleIds.includes(sampleId)) {
                downloadSelectedSampleIds = [
                    ...downloadSelectedSampleIds,
                    sampleId,
                ]
            }

            return
        }

        downloadSelectedSampleIds = downloadSelectedSampleIds.filter(
            (existingId) => existingId !== sampleId,
        )
    }

    const toggleVisibleDownloadSelection = (checked: boolean) => {
        batchDownloadMessage = ""
        batchDownloadError = ""

        if (checked) {
            const nextSelectedSampleIds = new Set(downloadSelectedSampleIds)

            for (const sampleAsset of dataStore.sampleAssets) {
                nextSelectedSampleIds.add(sampleAsset.uuid)
            }

            downloadSelectedSampleIds = [...nextSelectedSampleIds]
            return
        }

        const visibleSampleIds = new Set(
            dataStore.sampleAssets.map((sampleAsset) => sampleAsset.uuid),
        )

        downloadSelectedSampleIds = downloadSelectedSampleIds.filter(
            (sampleId) => !visibleSampleIds.has(sampleId),
        )
    }

    const downloadSelectedSamples = async () => {
        const samplesToDownload = [...selectedDownloadSamples]
        if (downloadsBusy || samplesToDownload.length === 0) {
            return
        }

        if (!isSamplesDirValid()) {
            batchDownloadMessage = ""
            batchDownloadError =
                "Choose a valid Samples Directory before downloading."
            settingsDialog.open = true
            return
        }

        batchDownloading = true
        batchDownloadMessage = ""
        batchDownloadError = ""
        loading.setCursor(true)

        try {
            const result = await saveSamples(samplesToDownload)

            if (result.savedPaths.length > 0) {
                batchDownloadMessage =
                    result.savedPaths.length === samplesToDownload.length
                        ? `Saved ${result.savedPaths.length} file${result.savedPaths.length === 1 ? "" : "s"}.`
                        : `Saved ${result.savedPaths.length} of ${samplesToDownload.length} files.`
            }

            if (result.failedSamples.length > 0) {
                batchDownloadError =
                    result.savedPaths.length > 0
                        ? `${result.failedSamples.length} file${result.failedSamples.length === 1 ? "" : "s"} failed. Check console for details.`
                        : `Couldn't save any of the ${samplesToDownload.length} selected files.`
                return
            }

            clearDownloadSelection()
        } catch (error) {
            console.error("Failed to download selected samples", error)
            batchDownloadMessage = ""
            batchDownloadError =
                error instanceof Error ? error.message : String(error)
        } finally {
            batchDownloading = false
            loading.setCursor(false)
        }
    }

    const importMatchingSamplesToTrack = async () => {
        if (downloadsBusy) {
            return
        }

        if (!bridgeReady) {
            bulkImportStatus = ""
            bulkImportError =
                "Bulk import to track is only available inside the REAPER WebView."
            return
        }

        if (!isSamplesDirValid()) {
            bulkImportStatus = ""
            bulkImportError =
                "Choose a valid Samples Directory before importing to the track."
            settingsDialog.open = true
            return
        }

        let requestedCount = 0

        try {
            requestedCount = parseBulkImportCount()
            bulkImportCountInput = requestedCount.toString()
        } catch (error) {
            bulkImportStatus = ""
            bulkImportError =
                error instanceof Error ? error.message : String(error)
            return
        }

        const querySnapshot = createAssetQuerySnapshot()
        bulkImporting = true
        bulkImportError = ""
        bulkImportStatus = "Collecting matching samples..."
        loading.setCursor(true)

        try {
            const { items } = await collectSampleAssetsForQuery(
                querySnapshot,
                requestedCount,
            )

            if (items.length === 0) {
                bulkImportStatus = ""
                bulkImportError =
                    "No matching samples were found for the current filters."
                return
            }

            const effectiveCount = items.length
            bulkImportStatus =
                effectiveCount < requestedCount
                    ? `Found ${effectiveCount} matching files. Importing all available results...`
                    : `Found ${effectiveCount} matching files. Saving and inserting...`

            const result = await saveAndInsertSamples(items, {
                onProgress: ({ current, phase, sampleAsset, total }) => {
                    bulkImportStatus =
                        phase === "saving"
                            ? `Prepared ${current}/${total}: ${sampleAsset.name}`
                            : `Inserting ${current}/${total}: ${sampleAsset.name}`
                },
            })

            if (result.insertedPaths.length > 0) {
                bulkImportStatus =
                    result.insertedPaths.length === effectiveCount
                        ? `Inserted ${result.insertedPaths.length} file${result.insertedPaths.length === 1 ? "" : "s"} to the track.`
                        : `Inserted ${result.insertedPaths.length} of ${effectiveCount} files to the track.`
            }

            if (result.failedSamples.length > 0) {
                bulkImportError =
                    result.insertedPaths.length > 0
                        ? `${result.failedSamples.length} file${result.failedSamples.length === 1 ? "" : "s"} failed during save or insert. Check console for details.`
                        : `Failed to add any of the ${effectiveCount} matching files to the track.`
                return
            }
        } catch (error) {
            console.error("Bulk import to track failed", error)
            bulkImportStatus = ""
            bulkImportError =
                error instanceof Error ? error.message : String(error)
        } finally {
            bulkImporting = false
            loading.setCursor(false)
        }
    }

    const gotoPrev = () => {
        const currentIndex = dataStore.sampleAssets.findIndex(
            (asset) => asset.uuid === globalAudio.currentAsset?.uuid
        )
        if (currentIndex > 0) {
            const sampleAsset = dataStore.sampleAssets[currentIndex - 1]
            void globalAudio
                .playSampleAsset(sampleAsset)
                .catch((error) =>
                    console.error("Failed to play previous sample", error),
                )
            const entryEl = document.getElementById(
                `sample-list-entry-${sampleAsset.uuid}`
            )
            if (entryEl)
                entryEl.scrollIntoView({ behavior: "smooth", block: "nearest" })
        }
    }

    const gotoNext = () => {
        const currentIndex = dataStore.sampleAssets.findIndex(
            (asset) => asset.uuid === globalAudio.currentAsset?.uuid
        )
        if (
            currentIndex !== -1 &&
            currentIndex + 1 < dataStore.sampleAssets.length
        ) {
            const sampleAsset = dataStore.sampleAssets[currentIndex + 1]
            void globalAudio
                .playSampleAsset(sampleAsset)
                .catch((error) =>
                    console.error("Failed to play next sample", error),
                )
            const entryEl = document.getElementById(
                `sample-list-entry-${sampleAsset.uuid}`
            )
            if (entryEl)
                entryEl.scrollIntoView({ behavior: "smooth", block: "nearest" })
        }
    }

    // const updateTagSummary = () =>
    //     dataStore.tag_summary.sort(
    //         (a: any, b: any) =>
    //             Number(dataStore.tags.includes(b.tag.uuid)) -
    //             Number(dataStore.tags.includes(a.tag.uuid))
    //     )

    onMount(() => {
        installSplicerrRuntimeBridge()
        installSplicerrTestApi()

        const handleScroll = () => {
            if (
                !loading.assets &&
                viewportRef.scrollTop + viewportRef.clientHeight >=
                    viewportRef.scrollHeight - viewportRef.clientHeight
            ) {
                queryStore.page += 1
                console.log("📃 End of list reached, loading more assets")
                fetchAssets()
            }
        }

        viewportRef.addEventListener("scroll", handleScroll)

        searchInputRef.focus()

        void (async () => {
            try {
                const api = await waitForReaperApiAvailability()
                bridgeReady = Boolean(api)
                await loadConfig()
                if (!isSamplesDirValid()) {
                    settingsDialog.open = true
                }
                fetchAssets()
            } catch (error) {
                console.error("Failed to initialize Splicerr browser", error)
                loading.fetchError =
                    error instanceof Error
                        ? error
                        : new Error(String(error))
            }
        })()

        return () => {
            viewportRef.removeEventListener("scroll", handleScroll)
        }
    })
</script>

<main class="flex flex-col size-full" data-splicerr-page="browser">
        <div class="flex flex-col p-4 gap-4">
        <div class="flex gap-4 justify-between items-center">
            <SettingsDialog />
            <SearchInput
                bind:value={queryStore.query}
                onsubmit={fetchAssets}
                class="flex-grow"
                bind:inputRef={searchInputRef}
            />
            <KeySelect
                bind:key={queryStore.key}
                bind:chord_type={queryStore.chord_type}
                onselect={fetchAssets}
            />
            <BpmSelect
                bind:bpm={queryStore.bpm}
                bind:min_bpm={queryStore.min_bpm}
                bind:max_bpm={queryStore.max_bpm}
                onsubmit={fetchAssets}
            />
            <AssetCategorySelect
                bind:asset_category_slug={queryStore.asset_category_slug}
                onselect={fetchAssets}
            />
        </div>

        <div
            class="transition-[height] ease-in-out overflow-clip"
            bind:this={tagsDrawerRef}
        >
            <div
                class="flex justify-between gap-2"
                bind:this={tagsContainerRef}
            >
                <div
                    class={cn(
                        "min-w-0 relative",
                        !expandTags &&
                            "pr-4 after:content-[''] after:absolute after:inset-y-0 after:right-0 after:w-4 after:bg-gradient-to-r after:from-transparent after:to-background after:pointer-events-none"
                    )}
                >
                    <div
                        class={cn(
                            "flex text-nowrap gap-1 overflow-clip flex-shrink",
                            expandTags && "flex-wrap"
                        )}
                    >
                        {#each dataStore.tag_summary as tag}
                            {@const active = dataStore.tags.includes(
                                tag.tag.uuid
                            )}
                            <TagBadge
                                label={tag.tag.label}
                                count={tag.count}
                                {active}
                                onclick={() => {
                                    if (active) {
                                        dataStore.tags.splice(
                                            dataStore.tags.indexOf(
                                                tag.tag.uuid
                                            ),
                                            1
                                        )
                                    } else {
                                        dataStore.tags.push(tag.tag.uuid)
                                    }
                                    // updateTagSummary()
                                    fetchAssets()
                                }}
                            />
                        {/each}
                    </div>
                </div>
                <Button
                    variant="outline"
                    size="icon"
                    onclick={() => {
                        expandTags = !expandTags
                        tick().then(() => {
                            tagsDrawerRef.style.height =
                                tagsContainerRef.offsetHeight + "px"
                        })
                    }}
                    class="shrink-0 h-6 px-5 text-muted-foreground"
                >
                    <ChevronDown
                        size="18"
                        class={cn(
                            "transition-transform ease-in-out",
                            expandTags ? "rotate-[-180deg]" : ""
                        )}
                    /></Button
                >
            </div>
        </div>

        {#if batchDownloadsEnabled}
        <div class="flex flex-wrap items-end gap-3 rounded-lg border p-3">
            <div class="min-w-40 flex-1">
                <div class="text-sm font-medium">Bulk Add To Track</div>
                <p class="text-xs text-muted-foreground">
                    Uses the current search, active tags, category, BPM/key and
                    sort order.
                </p>
            </div>
            <div class="w-28">
                <label
                    class="mb-1 block text-xs text-muted-foreground"
                    for="bulkImportCount"
                >
                    File count
                </label>
                <Input
                    id="bulkImportCount"
                    type="number"
                    min={1}
                    max={MAX_BULK_IMPORT_COUNT}
                    step={1}
                    bind:value={bulkImportCountInput}
                    disabled={downloadsBusy}
                />
            </div>
            <div class="flex flex-wrap gap-2">
                <Button
                    onclick={() => {
                        void importMatchingSamplesToTrack()
                    }}
                    disabled={downloadsBusy}
                >
                    {#if bulkImporting}
                        <LoaderCircle class="animate-spin" />
                        Importing...
                    {:else}
                        <Download />
                        Add first N to track
                    {/if}
                </Button>
                <Button
                    variant="outline"
                    onclick={() => {
                        void queueCurrentFiltersForTrack()
                    }}
                    disabled={downloadsBusy}
                >
                    Queue current filters
                </Button>
            </div>
        </div>

        <div class="flex flex-col gap-3 rounded-lg border p-3">
            <div class="flex flex-wrap items-start justify-between gap-3">
                <div class="min-w-40 flex-1">
                    <div class="text-sm font-medium">Download Queue</div>
                    <p class="text-xs text-muted-foreground">
                        Each queue item snapshots the current filters, selected
                        REAPER track and edit cursor at the moment you add it.
                    </p>
                </div>
                <div class="flex flex-wrap gap-2">
                    {#if importQueue.length > 0}
                        <Button
                            variant="outline"
                            size="sm"
                            onclick={clearImportQueue}
                            disabled={downloadsBusy}
                        >
                            Clear queue
                        </Button>
                        <Button
                            size="sm"
                            onclick={() => {
                                void runImportQueue()
                            }}
                            disabled={downloadsBusy}
                        >
                            {#if queueBusy}
                                <LoaderCircle class="animate-spin" />
                                Running...
                            {:else}
                                Run queue
                            {/if}
                        </Button>
                    {/if}
                </div>
            </div>

            {#if queueMessage || queueError}
                <div class="flex flex-wrap items-center gap-x-2 gap-y-1 text-xs">
                    {#if queueMessage}
                        <span class="text-muted-foreground">{queueMessage}</span>
                    {/if}
                    {#if queueError}
                        {#if queueMessage}
                            <span class="text-muted-foreground">|</span>
                        {/if}
                        <span class="text-warn">{queueError}</span>
                    {/if}
                </div>
            {/if}

            {#if importQueue.length === 0}
                <p class="text-xs text-muted-foreground">
                    No queued jobs yet.
                </p>
            {:else}
                <div class="flex flex-col gap-2">
                    {#each importQueue as queueEntry (queueEntry.id)}
                        <div class="rounded-md border p-3">
                            <div class="flex flex-wrap items-start justify-between gap-3">
                                <div class="min-w-0 flex-1">
                                    <div class="text-sm font-medium">
                                        {queueEntry.title}
                                    </div>
                                    <p class="text-xs text-muted-foreground">
                                        {queueEntry.summary}
                                    </p>
                                    <p class="text-xs text-muted-foreground">
                                        {describeQueueEntryTarget(queueEntry)}
                                    </p>
                                    <p class="text-xs text-muted-foreground">
                                        {queueEntry.statusDetail}
                                    </p>
                                    {#if queueEntry.error}
                                        <p class="text-xs text-warn">
                                            {queueEntry.error}
                                        </p>
                                    {/if}
                                </div>
                                <div class="flex items-center gap-2">
                                    <span class="text-xs text-muted-foreground">
                                        {queueStatusLabel(queueEntry.status)}
                                    </span>
                                    <Button
                                        variant="outline"
                                        size="sm"
                                        onclick={() => {
                                            removeQueueEntry(queueEntry.id)
                                        }}
                                        disabled={queueBusy}
                                    >
                                        Remove
                                    </Button>
                                </div>
                            </div>
                        </div>
                    {/each}
                </div>
            {/if}
        </div>
        {/if}

        <div class="flex flex-wrap justify-between items-end gap-2">
            <div class="flex flex-wrap items-center gap-x-2 gap-y-1 text-xs">
                <span class="text-muted-foreground">
                    {dataStore.total_records.toLocaleString()} results
                </span>
                {#if loopFitStatus.notice}
                    <span class="text-muted-foreground">|</span>
                    <span class="text-warn">{loopFitStatus.notice}</span>
                {/if}
                {#if bulkImportStatus}
                    <span class="text-muted-foreground">|</span>
                    <span class="text-muted-foreground">
                        {bulkImportStatus}
                    </span>
                {/if}
                {#if bulkImportError}
                    <span class="text-muted-foreground">|</span>
                    <span class="text-warn">{bulkImportError}</span>
                {/if}
                {#if downloadSelectedSampleIds.length > 0}
                    <span class="text-muted-foreground">|</span>
                    <span class="text-muted-foreground">
                        {downloadSelectedSampleIds.length} selected
                    </span>
                {/if}
                {#if batchDownloadMessage}
                    <span class="text-muted-foreground">|</span>
                    <span class="text-muted-foreground">
                        {batchDownloadMessage}
                    </span>
                {/if}
                {#if batchDownloadError}
                    <span class="text-muted-foreground">|</span>
                    <span class="text-warn">{batchDownloadError}</span>
                {/if}
            </div>
            <div class="flex flex-wrap items-center gap-2">
                {#if batchDownloadsEnabled && downloadSelectedSampleIds.length > 0}
                    <Button
                        variant="outline"
                        size="sm"
                        onclick={clearDownloadSelection}
                        disabled={downloadsBusy}
                    >
                        Clear
                    </Button>
                    <Button
                        size="sm"
                        onclick={() => {
                            void downloadSelectedSamples()
                        }}
                        disabled={downloadsBusy}
                    >
                        {#if batchDownloading}
                            <LoaderCircle class="animate-spin" />
                            Saving...
                        {:else}
                            <Download />
                            Download selected
                        {/if}
                    </Button>
                {/if}
                <Button
                    variant="outline"
                    size="icon"
                    onclick={() => {
                        queryStore.random_seed = randomSeed()
                        queryStore.sort = "random"
                        fetchAssets()
                    }}
                >
                    <Shuffle />
                </Button>
                <SortSelect
                    bind:sort={queryStore.sort}
                    onselect={fetchAssets}
                    order={queryStore.order}
                />
            </div>
        </div>

        <div class="flex flex-col gap-2">
            <Separator />
            <div
                class="flex gap-2 items-center justify-between overflow-clip px-2"
            >
                {#if batchDownloadsEnabled}
                    <div class="flex w-6 flex-shrink-0 justify-center">
                        <Checkbox
                            checked={allVisibleDownloadSelected}
                            disabled={downloadsBusy || dataStore.sampleAssets.length === 0}
                            indeterminate={someVisibleDownloadSelected &&
                                !allVisibleDownloadSelected}
                            aria-label="Select all visible samples"
                            onclick={() => {
                                toggleVisibleDownloadSelection(
                                    !allVisibleDownloadSelected,
                                )
                            }}
                        />
                    </div>
                {/if}
                <div class="w-12 flex-shrink-0 text-xs text-muted-foreground">
                    Pack
                </div>
                <div
                    class="w-12 flex-shrink-0 text-xs text-muted-foreground"
                ></div>
                <SortHeader
                    value="name"
                    label="Filename"
                    sort={queryStore.sort}
                    order={queryStore.order}
                    onsort={updateSort}
                    class="min-w-32 w-96 flex-[3_1_auto]"
                />
                <div class="min-w-32 w-[150px] flex-grow md:block hidden"></div>
                <SortHeader
                    value="duration"
                    label="Time"
                    sort={queryStore.sort}
                    order={queryStore.order}
                    onsort={updateSort}
                    class="flex-shrink-0 w-14 flex-grow"
                />
                <SortHeader
                    value="key"
                    label="Key"
                    sort={queryStore.sort}
                    order={queryStore.order}
                    onsort={updateSort}
                    class="flex-shrink-0 w-14 flex-grow"
                />
                <SortHeader
                    value="bpm"
                    label="BPM"
                    sort={queryStore.sort}
                    order={queryStore.order}
                    onsort={updateSort}
                    class="flex-shrink-0 w-14 flex-grow"
                />
            </div>
            <ProgressLoading
                loading={loading.assets || loading.waveformsCount > 0}
            />
        </div>
    </div>
    <ScrollArea
        class="px-4 flex-grow before:content-[''] before:absolute before:inset-x-0 before:top-0 before:h-4 before:bg-gradient-to-t before:from-transparent before:to-background before:pointer-events-none after:content-[''] after:absolute after:inset-x-0 after:bottom-0 after:h-4 after:bg-gradient-to-b after:from-transparent after:to-background after:pointer-events-none"
        bind:viewportRef
        onkeydown={(e) => {
            switch (e.key) {
                case "ArrowUp":
                    e.preventDefault()
                    gotoPrev()
                    break
                case "ArrowDown":
                    e.preventDefault()
                    gotoNext()
                    break
                case "ArrowLeft":
                    e.preventDefault()
                    gotoPrev()
                    break
                case "ArrowRight":
                    e.preventDefault()
                    gotoNext()
                    break
                case " ":
                    e.preventDefault()
                    void globalAudio
                        .togglePlay()
                        .catch((error) =>
                            console.error("Failed to toggle playback", error),
                        )
                    break
            }
        }}
    >
        <div class="flex flex-col py-2 size-full">
            {#each dataStore.sampleAssets as sampleAsset, index (sampleAsset.uuid)}
                {@const selected =
                    globalAudio.currentAsset?.uuid == sampleAsset.uuid}
                <SampleListEntry
                    {sampleAsset}
                    downloadSelected={downloadSelectedSampleIds.includes(
                        sampleAsset.uuid,
                    )}
                    downloadSelectionDisabled={downloadsBusy}
                    showDownloadSelection={batchDownloadsEnabled}
                    ontoggleDownloadSelection={(checked) => {
                        toggleDownloadSelection(sampleAsset.uuid, checked)
                    }}
                    {selected}
                    playing={selected && !globalAudio.paused}
                />
                {#if index < dataStore.sampleAssets.length - 1}
                    <div
                        class={selected || index + 1 == selectedSampleIndex
                            ? "px-2"
                            : ""}
                    >
                        <Separator />
                    </div>
                {/if}
            {:else}
                <div
                    class="flex flex-col gap-2 justify-center items-center size-full text-muted-foreground"
                >
                    {#if loading.fetchError}
                        <Ghost size="48" />
                        <p class="font-bold text-xl">Something went wrong :/</p>
                        <p class="text-sm">Couldn't load any samples</p>
                        <Button onclick={fetchAssets}>Retry</Button>
                    {:else if loading.beforeFirstLoad}
                        <Smile size="48" />
                        <p class="font-bold text-xl">Hey there!</p>
                        <p class="text-sm">Make some cool music, will ya?</p>
                    {:else}
                        <Search size="48" />
                        <p class="font-bold text-xl">No results</p>
                        <p class="text-sm">Try different keywords</p>
                    {/if}
                </div>
            {/each}
            {#if loading.fetchError && dataStore.sampleAssets.length > 0}
                <div
                    class="flex flex-col py-8 gap-2 justify-center items-center text-muted-foreground"
                >
                    <Ghost size="48" />
                    <p class="font-bold text-xl">Something went wrong :/</p>
                    <p class="text-sm">Couldn't load any more samples</p>
                    <Button onclick={fetchAssets}>Retry</Button>
                </div>
            {/if}
        </div>
    </ScrollArea>
    <AudioPlayer onprev={gotoPrev} onnext={gotoNext} />
</main>
