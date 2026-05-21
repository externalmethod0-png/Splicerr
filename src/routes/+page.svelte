<script lang="ts">
    import SampleListEntry from "./sample-list-entry.svelte"
    import QueueTagFilter, {
        type QueueTagOption,
    } from "$lib/components/queue-tag-filter.svelte"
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
    import FileDown from "lucide-svelte/icons/file-down"
    import FileUp from "lucide-svelte/icons/file-up"
    import Minus from "lucide-svelte/icons/minus"
    import X from "lucide-svelte/icons/x"
    import LoaderCircle from "lucide-svelte/icons/loader-circle"
    import Button from "$lib/components/ui/button/button.svelte"
    import JobCenter from "$lib/components/job-center.svelte"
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
        saveConfig,
        settingsDialog,
    } from "$lib/shared/config.svelte"
    import type {
        AssetCategorySlug,
        AssetSortType,
        SampleAsset,
        SortOrder,
    } from "$lib/splice/types"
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
        chord_types as availableChordTypes,
        fetchTagOptionsForQuery,
        keys as availableKeys,
        randomSeed,
    } from "$lib/shared/store.svelte"
    import { shouldForceDescendingOrder } from "$lib/shared/release-logic"
    import SettingsDialog from "$lib/components/settings-dialog.svelte"
    import { saveAndInsertSamples, saveSamples } from "$lib/shared/files.svelte"
    import {
        loadPersistentImportQueue,
        savePersistentImportQueue,
    } from "$lib/shared/import-queue-persistence"
    import {
        applyImportQueueEditDraft,
        createFailedQueueSampleSnapshots,
        createImportQueueEditDraft,
        createImportedQueuePresetEntries,
        createImportQueueEntrySummary,
        createImportQueueEntryTitle,
        createQueuePresetTrackKey,
        createQueuePresetTrackRequests,
        parseImportQueuePresetText,
        serializeImportQueuePreset,
        type ImportQueueEditDraft,
        type ImportQueueEntryStatus,
        type PersistentImportQueueEntry,
    } from "$lib/shared/import-queue-persistence-logic"
    import {
        cancelJob,
        completeJob,
        createFailedJob,
        createJob,
        failJob,
        updateJob,
    } from "$lib/shared/job-center.svelte"
    import { isCancelledError, throwIfAborted } from "$lib/shared/cancellation"
    import KeySelect from "$lib/components/key-select.svelte"
    import {
        captureInsertTarget,
        createPresetInsertTargets,
        waitForReaperApiAvailability,
    } from "../shims/native-bridge"

    const DEFAULT_SCALE = 0.8
    const DEFAULT_BULK_IMPORT_COUNT = 1500
    const MAX_BULK_IMPORT_COUNT = 5000
    const QUEUE_CATEGORY_OPTIONS: AssetCategorySlug[] = ["loop", "oneshot"]
    const QUEUE_ORDER_OPTIONS: SortOrder[] = ["DESC", "ASC"]
    const QUEUE_SORT_OPTIONS: AssetSortType[] = [
        "relevance",
        "popularity",
        "recency",
        "random",
        "name",
        "duration",
        "bpm",
        "key",
    ]

    type QueueEntryStatus = ImportQueueEntryStatus
    type ImportQueueEntry = PersistentImportQueueEntry

    interface BulkImportRequest {
        insertTarget: SplicerrInsertTarget
        querySnapshot: AssetQuerySnapshot
        requestedCount: number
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

    let bulkToolsExpanded = $state(false)
    let editQueueEntryId = $state<string | null>(null)
    let expandTags = $state(false)
    let queuePanelExpanded = $state(false)
    let queueToolsExpanded = $state(false)
    let queueEditDraft = $state<ImportQueueEditDraft | null>(null)
    let queueEditError = $state("")

    let viewportRef = $state<HTMLElement>(null!)
    let tagsContainerRef = $state<HTMLElement>(null!)
    let tagsDrawerRef = $state<HTMLElement>(null!)
    let searchInputRef = $state<HTMLInputElement>(null!)
    let queuePresetInputRef = $state<HTMLInputElement>(null!)
    let downloadSelectedSampleIds = $state<string[]>([])
    let batchDownloadMessage = $state("")
    let batchDownloadError = $state("")
    let batchDownloading = $state(false)
    let batchDownloadAbortController = $state<AbortController | null>(null)
    let bulkImportCountInput = $state(DEFAULT_BULK_IMPORT_COUNT.toString())
    let bulkImportAbortController = $state<AbortController | null>(null)
    let bulkImportError = $state("")
    let bulkImportStatus = $state("")
    let bulkImporting = $state(false)
    let importQueue = $state<ImportQueueEntry[]>([])
    let importQueuePersistenceReady = false
    let queueAbortController = $state<AbortController | null>(null)
    let queueBusy = $state(false)
    let queueError = $state("")
    let queueTagOptionsByEntryId = $state<Record<string, QueueTagOption[]>>({})
    let queueTagOptionsErrorByEntryId = $state<Record<string, string>>({})
    let queueTagOptionsLoadingId = $state<string | null>(null)
    let queueMessage = $state("")
    let queuePresetBusy = $state(false)
    let queuePersistenceError = $state("")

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

    const failedQueueEntryCount = $derived(
        importQueue.filter(
            (queueEntry) =>
                queueEntry.status === "failed" ||
                queueEntry.status === "cancelled",
        ).length,
    )

    const failedQueueSampleCount = $derived(
        importQueue.reduce(
            (total, queueEntry) => total + queueEntry.failedSamples.length,
            0,
        ),
    )

    const pendingQueueEntryCount = $derived(
        importQueue.filter((queueEntry) => queueEntry.status !== "done").length,
    )

    const hasActiveTagFilters = $derived(
        dataStore.tags.length > 0 || dataStore.excluded_tags.length > 0,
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

    const applyTagFilterChange = () => {
        clearDownloadSelection()
        fetchAssets()
    }

    const removeTagId = (tagIds: string[], tagId: string) =>
        tagIds.filter((existingTagId) => existingTagId !== tagId)

    const togglePositiveTag = (tagId: string) => {
        if (dataStore.tags.includes(tagId)) {
            dataStore.tags = removeTagId(dataStore.tags, tagId)
        } else {
            dataStore.tags = [...dataStore.tags, tagId]
            dataStore.excluded_tags = removeTagId(
                dataStore.excluded_tags,
                tagId,
            )
        }

        applyTagFilterChange()
    }

    const toggleNegativeTag = (tagId: string) => {
        if (dataStore.excluded_tags.includes(tagId)) {
            dataStore.excluded_tags = removeTagId(
                dataStore.excluded_tags,
                tagId,
            )
        } else {
            dataStore.excluded_tags = [...dataStore.excluded_tags, tagId]
            dataStore.tags = removeTagId(dataStore.tags, tagId)
        }

        applyTagFilterChange()
    }

    const resetTagFilters = () => {
        if (!hasActiveTagFilters) {
            return
        }

        dataStore.tags = []
        dataStore.excluded_tags = []
        applyTagFilterChange()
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

    const persistImportQueueState = async () => {
        if (!importQueuePersistenceReady) {
            return
        }

        try {
            await savePersistentImportQueue(importQueue)
            queuePersistenceError = ""
        } catch (error) {
            console.error("Failed to persist import queue", error)
            queuePersistenceError =
                error instanceof Error ? error.message : String(error)
        }
    }

    const persistImportQueueStateSoon = () => {
        void persistImportQueueState()
    }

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
        const secs = Math.floor((totalMilliseconds % 60_000) / 1000)
        const ms = totalMilliseconds % 1000

        return `${hours.toString().padStart(2, "0")}:${minutes.toString().padStart(2, "0")}:${secs.toString().padStart(2, "0")}.${ms.toString().padStart(3, "0")}`
    }

    const describeInsertTarget = (insertTarget: SplicerrInsertTarget) =>
        `Track: ${basenameWindowsPath(insertTarget.trackName)} @ ${formatQueueCursorPosition(insertTarget.cursorPosition)}`

    const describeQueueEntryTarget = (entry: ImportQueueEntry) =>
        describeInsertTarget(entry.insertTarget)

    const findTagLabel = (
        tagId: string,
        labelMap: Record<string, string> = {},
    ) => {
        if (labelMap[tagId]) {
            return labelMap[tagId]
        }

        const summaryTag = dataStore.tag_summary.find(
            (entry) => entry.tag.uuid === tagId,
        )?.tag
        if (summaryTag) {
            return summaryTag.label
        }

        for (const sampleAsset of dataStore.sampleAssets) {
            const sampleTag = sampleAsset.tags.find((tag) => tag.uuid === tagId)
            if (sampleTag) {
                return sampleTag.label
            }
        }

        return tagId
    }

    const describeTagIds = (
        tagIds: string[],
        labelMap: Record<string, string> = {},
    ) =>
        tagIds.length > 0
            ? tagIds.map((tagId) => findTagLabel(tagId, labelMap)).join(", ")
            : "None"

    const createQueueTagOptions = (draft: ImportQueueEditDraft) => {
        const tagMap = new Map<string, QueueTagOption>()

        ;(queueTagOptionsByEntryId[draft.id] ?? []).forEach((tag) => {
            tagMap.set(tag.id, tag)
        })

        dataStore.tag_summary.forEach((entry) => {
            if (!tagMap.has(entry.tag.uuid)) {
                tagMap.set(entry.tag.uuid, {
                    count: entry.count,
                    id: entry.tag.uuid,
                    label: entry.tag.label,
                })
            }
        })

        dataStore.sampleAssets.forEach((sampleAsset) => {
            sampleAsset.tags.forEach((tag) => {
                if (!tagMap.has(tag.uuid)) {
                    tagMap.set(tag.uuid, {
                        id: tag.uuid,
                        label: tag.label,
                    })
                }
            })
        })

        ;[...draft.tags, ...draft.excluded_tags].forEach((tagId) => {
            if (!tagMap.has(tagId)) {
                tagMap.set(tagId, {
                    id: tagId,
                    label: findTagLabel(tagId, draft.tagLabels),
                })
            }
        })

        return [...tagMap.values()]
    }

    const parseQueueDraftNumber = (value: string, label: string) => {
        const normalizedValue = value.trim()
        if (!normalizedValue) {
            return null
        }

        const parsed = Number.parseInt(normalizedValue, 10)
        if (!Number.isFinite(parsed) || parsed < 0) {
            throw new Error(`${label} must be a positive number.`)
        }

        return parsed
    }

    const createQueueTagLookupSnapshot = (
        draft: ImportQueueEditDraft,
    ): AssetQuerySnapshot => ({
        asset_category_slug: draft.asset_category_slug || null,
        bpm: draft.bpm.trim() || null,
        chord_type: draft.chord_type || null,
        excluded_tags: [],
        key: draft.key || null,
        max_bpm: parseQueueDraftNumber(draft.max_bpm, "Max BPM"),
        min_bpm: parseQueueDraftNumber(draft.min_bpm, "Min BPM"),
        order: draft.order,
        query: draft.query.trim(),
        random_seed: draft.random_seed.trim() || "0",
        sort: draft.sort,
        tag_labels: {},
        tags: [],
    })

    const loadQueueTagOptionsForDraft = async (
        draft: ImportQueueEditDraft | null = queueEditDraft,
    ) => {
        if (!draft) {
            return
        }

        queueTagOptionsLoadingId = draft.id
        queueTagOptionsErrorByEntryId = {
            ...queueTagOptionsErrorByEntryId,
            [draft.id]: "",
        }

        try {
            const tagOptions = await fetchTagOptionsForQuery(
                createQueueTagLookupSnapshot(draft),
            )
            queueTagOptionsByEntryId = {
                ...queueTagOptionsByEntryId,
                [draft.id]: tagOptions,
            }

            if (queueEditDraft?.id === draft.id) {
                const nextTagLabels = {
                    ...queueEditDraft.tagLabels,
                    ...Object.fromEntries(
                        tagOptions.map((tag) => [tag.id, tag.label]),
                    ),
                }
                queueEditDraft = {
                    ...queueEditDraft,
                    tagLabels: nextTagLabels,
                }
            }
        } catch (error) {
            queueTagOptionsErrorByEntryId = {
                ...queueTagOptionsErrorByEntryId,
                [draft.id]:
                    error instanceof Error ? error.message : String(error),
            }
        } finally {
            if (queueTagOptionsLoadingId === draft.id) {
                queueTagOptionsLoadingId = null
            }
        }
    }

    const queueStatusLabel = (status: QueueEntryStatus) => {
        switch (status) {
            case "cancelled":
                return "Cancelled"
            case "done":
                return "Completed"
            case "failed":
                return "Failed"
            case "queued":
                return "Queued"
            case "running":
                return "Processing..."
        }
    }

    const formatFirstFailure = (
        failedSamples: Array<{ error: Error; sampleAsset: { name: string } }>,
    ) => {
        const firstFailure = failedSamples[0]
        if (!firstFailure) {
            return ""
        }

        return `${firstFailure.error.message} (${firstFailure.sampleAsset.name})`
    }

    const createPreflightFailureJob = (
        operation: "download" | "import",
        title: string,
        error: unknown,
        retry?: () => void,
    ) => {
        createFailedJob({
            error: error instanceof Error ? error.message : String(error),
            operation,
            retry,
            title,
        })
    }

    const closeQueueEditor = () => {
        editQueueEntryId = null
        queueEditDraft = null
        queueEditError = ""
    }

    const editQueueEntry = (queueEntry: ImportQueueEntry) => {
        const draft = createImportQueueEditDraft(queueEntry)
        queueToolsExpanded = true
        queuePanelExpanded = true
        editQueueEntryId = queueEntry.id
        queueEditDraft = draft
        queueEditError = ""
        void loadQueueTagOptionsForDraft(draft)
    }

    const saveQueueEntryEdit = () => {
        if (!queueEditDraft) {
            return
        }

        try {
            const draft = queueEditDraft
            const sourceEntry = importQueue.find(
                (queueEntry) => queueEntry.id === draft.id,
            )
            if (!sourceEntry) {
                queueMessage = "Queue item was not found."
                queueError = ""
                closeQueueEditor()
                return
            }

            const editedEntry = applyImportQueueEditDraft(sourceEntry, draft)
            importQueue = importQueue.map((queueEntry) =>
                queueEntry.id === draft.id ? editedEntry : queueEntry,
            )

            queueEditError = ""
            queueMessage = `Updated queue item: ${editedEntry.title}.`
            queueError = ""
            closeQueueEditor()
            persistImportQueueStateSoon()
        } catch (error) {
            queueEditError =
                error instanceof Error ? error.message : String(error)
        }
    }

    const useSelectedTrackForQueueDraft = async () => {
        if (!queueEditDraft || !bridgeReady) {
            return
        }

        try {
            const insertTarget = await captureRequiredInsertTarget()
            queueEditDraft = {
                ...queueEditDraft,
                insertTarget,
            }
            queueEditError = ""
        } catch (error) {
            queueEditError =
                error instanceof Error ? error.message : String(error)
        }
    }

    const updateProcessingJobProgress = (
        jobId: string,
        progress: {
            current: number
            phase: "inserting" | "saving"
            sampleAsset: SampleAsset
            total: number
        },
    ) => {
        const isSaving = progress.phase === "saving"
        updateJob(jobId, {
            current: progress.current,
            detail: `${isSaving ? "Caching" : "Inserting"} ${progress.current}/${progress.total}: ${progress.sampleAsset.name}`,
            operation: isSaving ? "cache" : "insert",
            total: progress.total,
        })
    }

    const createSavedDetail = (savedCount: number, skippedCount: number) => {
        const parts = []

        if (savedCount > 0) {
            parts.push(
                `Saved ${savedCount} file${savedCount === 1 ? "" : "s"}`,
            )
        }

        if (skippedCount > 0) {
            parts.push(
                `skipped ${skippedCount} already downloaded`,
            )
        }

        return parts.length > 0 ? `${parts.join(", ")}.` : "Nothing saved."
    }

    const captureRequiredInsertTarget = async () => {
        try {
            const insertTarget = await captureInsertTarget()
            if (!insertTarget) {
                throw new Error(
                    "Select exactly one REAPER track before adding files to the track.",
                )
            }

            return insertTarget
        } catch (error) {
            throw error instanceof Error ? error : new Error(String(error))
        }
    }

    const queueCurrentFiltersForTrack = async () => {
        if (downloadsBusy) {
            return
        }

        const retry = () => {
            void queueCurrentFiltersForTrack()
        }

        if (!bridgeReady) {
            queueMessage = ""
            queueError =
                "Queuing is only available inside the REAPER WebView."
            createPreflightFailureJob(
                "import",
                "Queue current filters",
                queueError,
                retry,
            )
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
            createPreflightFailureJob(
                "import",
                "Queue current filters",
                queueError,
                retry,
            )
            return
        }

        let insertTarget: SplicerrInsertTarget
        try {
            insertTarget = await captureRequiredInsertTarget()
        } catch (error) {
            queueMessage = ""
            queueError =
                error instanceof Error ? error.message : String(error)
            createPreflightFailureJob(
                "import",
                "Queue current filters",
                queueError,
                retry,
            )
            return
        }

        const querySnapshot = createAssetQuerySnapshot()
        const title = createImportQueueEntryTitle(querySnapshot)

        const entry: ImportQueueEntry = {
            count: requestedCount,
            error: "",
            failedSamples: [],
            id: createQueueEntryId(),
            insertTarget,
            insertedCount: 0,
            querySnapshot,
            resolvedCount: null,
            status: "queued",
            statusDetail: "Waiting to run...",
            summary: createImportQueueEntrySummary(requestedCount),
            title,
        }

        importQueue.push(entry)
        queueToolsExpanded = true
        queuePanelExpanded = true
        queueMessage = "Added to queue."
        queueError = ""
        persistImportQueueStateSoon()
    }

    const removeQueueEntry = (id: string) => {
        if (editQueueEntryId === id) {
            closeQueueEditor()
        }
        importQueue = importQueue.filter((entry) => entry.id !== id)
        persistImportQueueStateSoon()
    }

    const clearImportQueue = () => {
        importQueue = []
        closeQueueEditor()
        queueMessage = ""
        queueError = ""
        persistImportQueueStateSoon()
    }

    const createQueuePresetFileName = () =>
        `splicerr-queue-preset-${new Date()
            .toISOString()
            .slice(0, 19)
            .replace(/[T:]/g, "-")}.json`

    const downloadTextFile = (fileName: string, text: string) => {
        const blob = new Blob([text], { type: "application/json" })
        const url = URL.createObjectURL(blob)
        const anchor = document.createElement("a")
        anchor.href = url
        anchor.download = fileName
        anchor.rel = "noopener"
        document.body.appendChild(anchor)
        anchor.click()
        anchor.remove()
        window.setTimeout(() => URL.revokeObjectURL(url), 0)
    }

    const exportImportQueuePreset = () => {
        if (importQueue.length === 0) {
            return
        }

        const fileName = createQueuePresetFileName()
        downloadTextFile(
            fileName,
            serializeImportQueuePreset(importQueue, {
                name: fileName.replace(/\.json$/i, ""),
            }),
        )
        queueMessage = `Exported ${importQueue.length} queue item${importQueue.length === 1 ? "" : "s"} to preset.`
        queueError = ""
    }

    const importQueuePresetFile = async (file: File | null) => {
        if (!file || downloadsBusy || queuePresetBusy) {
            return
        }

        const retry = () => {
            queuePresetInputRef?.click()
        }

        queuePresetBusy = true
        queueMessage = "Loading queue preset..."
        queueError = ""

        try {
            if (!bridgeReady) {
                throw new Error(
                    "Queue presets can be imported inside the REAPER WebView.",
                )
            }

            const importedPresetEntries = parseImportQueuePresetText(
                await file.text(),
            )

            if (importedPresetEntries.length === 0) {
                throw new Error("Queue preset does not contain any valid items.")
            }

            const presetTrackRequests =
                createQueuePresetTrackRequests(importedPresetEntries)
            const localTrackTargets = await createPresetInsertTargets(
                presetTrackRequests,
            )

            if (!localTrackTargets) {
                throw new Error(
                    "Queue presets with track creation can be imported inside the REAPER WebView.",
                )
            }

            if (localTrackTargets.length !== presetTrackRequests.length) {
                throw new Error(
                    "REAPER returned an incomplete preset track mapping.",
                )
            }

            const localTargetsBySourceTrackKey = new Map(
                presetTrackRequests.map((request, index) => [
                    request.sourceTrackKey,
                    localTrackTargets[index],
                ]),
            )

            const importedQueueEntries = createImportedQueuePresetEntries(
                importedPresetEntries,
                {
                    createId: createQueueEntryId,
                    resolveInsertTarget: (entry) => {
                        const localTrackTarget = localTargetsBySourceTrackKey.get(
                            createQueuePresetTrackKey(entry),
                        )

                        if (!localTrackTarget) {
                            throw new Error(
                                `Preset track mapping is missing for ${entry.insertTarget.trackName}.`,
                            )
                        }

                        return {
                            ...localTrackTarget,
                            cursorPosition: Math.max(
                                0,
                                entry.insertTarget.cursorPosition,
                            ),
                        }
                    },
                },
            )
            importQueue = [...importQueue, ...importedQueueEntries]
            queueToolsExpanded = true
            queuePanelExpanded = true
            queueMessage = `Imported ${importedQueueEntries.length} queue item${importedQueueEntries.length === 1 ? "" : "s"} and created ${presetTrackRequests.length} track${presetTrackRequests.length === 1 ? "" : "s"} from preset.`
            await persistImportQueueState()
        } catch (error) {
            queueMessage = ""
            queueError = error instanceof Error ? error.message : String(error)
            createPreflightFailureJob(
                "import",
                "Import queue preset",
                queueError,
                retry,
            )
        } finally {
            queuePresetBusy = false
            if (queuePresetInputRef) {
                queuePresetInputRef.value = ""
            }
        }
    }

    const resetQueueEntryForRetry = (
        queueEntry: ImportQueueEntry,
        options: { failedSamplesOnly?: boolean } = {},
    ) => {
        queueEntry.error = ""
        queueEntry.status = "queued"
        if (options.failedSamplesOnly) {
            queueEntry.statusDetail = `Waiting to retry ${queueEntry.failedSamples.length} failed sample${queueEntry.failedSamples.length === 1 ? "" : "s"}...`
            return
        }

        queueEntry.failedSamples = []
        queueEntry.insertedCount = 0
        queueEntry.resolvedCount = null
        queueEntry.statusDetail = "Waiting to retry..."
    }

    const retryFailedQueueSamples = async (entryIds?: string[]) => {
        if (downloadsBusy) {
            return
        }

        const entryIdFilter = entryIds ? new Set(entryIds) : null
        const retryEntries = importQueue.filter(
            (queueEntry) =>
                queueEntry.failedSamples.length > 0 &&
                (!entryIdFilter || entryIdFilter.has(queueEntry.id)),
        )
        const retryEntryIds = retryEntries.map((queueEntry) => queueEntry.id)
        const retrySampleCount = retryEntries.reduce(
            (total, queueEntry) => total + queueEntry.failedSamples.length,
            0,
        )

        if (retryEntryIds.length === 0) {
            return
        }

        for (const queueEntry of retryEntries) {
            resetQueueEntryForRetry(queueEntry, {
                failedSamplesOnly: true,
            })
        }

        queueMessage = `Retrying ${retrySampleCount} failed sample${retrySampleCount === 1 ? "" : "s"}...`
        queueError = ""
        await persistImportQueueState()
        await runImportQueue({
            entryIds: retryEntryIds,
            retryFailedSamplesOnly: true,
            title: `Retry ${retrySampleCount} failed sample${retrySampleCount === 1 ? "" : "s"}`,
        })
    }

    const retryFailedQueueEntries = async () => {
        if (downloadsBusy) {
            return
        }

        const failedEntryIds = importQueue
            .filter(
                (queueEntry) =>
                    queueEntry.status === "failed" ||
                    queueEntry.status === "cancelled",
            )
            .map((queueEntry) => queueEntry.id)

        if (failedEntryIds.length === 0) {
            return
        }

        for (const queueEntry of importQueue) {
            if (failedEntryIds.includes(queueEntry.id)) {
                resetQueueEntryForRetry(queueEntry)
            }
        }

        queueMessage = `Retrying ${failedEntryIds.length} failed queue item${failedEntryIds.length === 1 ? "" : "s"}...`
        queueError = ""
        await persistImportQueueState()
        await runImportQueue({
            entryIds: failedEntryIds,
            title: "Retry failed queue items",
        })
    }

    const runImportQueue = async (
        options: {
            entryIds?: string[]
            retryFailedSamplesOnly?: boolean
            title?: string
        } = {},
    ) => {
        if (downloadsBusy || importQueue.length === 0) {
            return
        }

        const retry = () => {
            void runImportQueue(options)
        }

        if (!isSamplesDirValid()) {
            queueMessage = ""
            queueError =
                "Choose a valid Samples Directory before running the queue."
            createPreflightFailureJob("import", "Run import queue", queueError, retry)
            settingsDialog.open = true
            return
        }

        const entryIdFilter = options.entryIds
            ? new Set(options.entryIds)
            : null
        const pendingQueueEntries = importQueue.filter(
            (queueEntry) =>
                queueEntry.status !== "done" &&
                (!entryIdFilter || entryIdFilter.has(queueEntry.id)) &&
                (!options.retryFailedSamplesOnly ||
                    queueEntry.failedSamples.length > 0),
        )
        if (pendingQueueEntries.length === 0) {
            return
        }
        const pendingQueueEntryIds = new Set(
            pendingQueueEntries.map((queueEntry) => queueEntry.id),
        )

        const abortController = new AbortController()
        const jobId = createJob({
            cancel: () => abortController.abort(),
            detail: `Preparing ${pendingQueueEntries.length} queue item${pendingQueueEntries.length === 1 ? "" : "s"}...`,
            operation: "import",
            retry,
            title: options.title ?? "Run import queue",
            total: pendingQueueEntries.length,
        })
        queueAbortController = abortController
        queueBusy = true
        queueMessage = "Processing queue..."
        queueError = ""
        loading.setCursor(true)

        try {
            let completedEntryCount = 0
            let failedEntryCount = 0
            let processedEntryCount = 0
            const insertedPaths: string[] = []

            for (const queueEntry of importQueue) {
                throwIfAborted(abortController.signal)

                if (!pendingQueueEntryIds.has(queueEntry.id)) {
                    continue
                }

                const queueEntryNumber = processedEntryCount + 1
                const retryingFailedSamples = Boolean(
                    options.retryFailedSamplesOnly &&
                        queueEntry.failedSamples.length > 0,
                )
                const failedSampleAssets = retryingFailedSamples
                    ? queueEntry.failedSamples.map(
                          (failedSample) => failedSample.sampleAsset,
                      )
                    : []
                const insertedCountBeforeRetry = retryingFailedSamples
                    ? queueEntry.insertedCount
                    : 0

                queueEntry.status = "running"
                queueEntry.statusDetail = retryingFailedSamples
                    ? `Retrying ${failedSampleAssets.length} failed sample${failedSampleAssets.length === 1 ? "" : "s"}...`
                    : "Collecting matching samples..."
                queueEntry.error = ""
                if (!retryingFailedSamples) {
                    queueEntry.failedSamples = []
                    queueEntry.insertedCount = 0
                    queueEntry.resolvedCount = null
                }
                persistImportQueueStateSoon()
                updateJob(jobId, {
                    current: processedEntryCount,
                    detail: retryingFailedSamples
                        ? `Retrying failed samples ${queueEntryNumber}/${pendingQueueEntries.length}: ${queueEntry.title}`
                        : `Collecting ${queueEntryNumber}/${pendingQueueEntries.length}: ${queueEntry.title}`,
                    operation: "import",
                    total: pendingQueueEntries.length,
                })

                try {
                    const items = retryingFailedSamples
                        ? failedSampleAssets
                        : (
                              await collectSampleAssetsForQuery(
                                  queueEntry.querySnapshot,
                                  queueEntry.count,
                                  {
                                      onProgress: ({
                                          collected,
                                          page,
                                          requested,
                                          totalPages,
                                      }) => {
                                          queueEntry.statusDetail = `Collected ${Math.min(collected, requested)}/${requested} matching samples (page ${page}/${totalPages}).`
                                          updateJob(jobId, {
                                              current: processedEntryCount,
                                              detail: `Collecting queue item ${queueEntryNumber}/${pendingQueueEntries.length}: ${Math.min(collected, requested)}/${requested} samples`,
                                              operation: "import",
                                              total: pendingQueueEntries.length,
                                          })
                                      },
                                      signal: abortController.signal,
                                  },
                              )
                          ).items
                    throwIfAborted(abortController.signal)

                    if (retryingFailedSamples) {
                        if (queueEntry.resolvedCount === null) {
                            queueEntry.resolvedCount =
                                insertedCountBeforeRetry + items.length
                        }
                    } else {
                        queueEntry.resolvedCount = items.length
                    }

                    if (items.length === 0) {
                        queueEntry.status = "failed"
                        queueEntry.statusDetail = retryingFailedSamples
                            ? "No failed samples are available to retry."
                            : "No matching samples found."
                        queueEntry.error = retryingFailedSamples
                            ? "This queue item does not have saved failed sample snapshots."
                            : "No matching samples were found for the filters in this queue item."
                        failedEntryCount += 1
                        processedEntryCount += 1
                        persistImportQueueStateSoon()
                        updateJob(jobId, {
                            current: processedEntryCount,
                            detail: retryingFailedSamples
                                ? `Queue item ${queueEntryNumber}/${pendingQueueEntries.length} has no failed samples to retry.`
                                : `Queue item ${queueEntryNumber}/${pendingQueueEntries.length} found no matching samples.`,
                            failedCount: failedEntryCount,
                        })
                        continue
                    }

                    queueEntry.statusDetail = retryingFailedSamples
                        ? `Retrying ${items.length} failed file${items.length === 1 ? "" : "s"}...`
                        : `Saving and inserting ${items.length} file${items.length === 1 ? "" : "s"}...`
                    updateJob(jobId, {
                        detail: retryingFailedSamples
                            ? `Retrying ${queueEntryNumber}/${pendingQueueEntries.length}: ${items.length} failed file${items.length === 1 ? "" : "s"}`
                            : `Preparing ${queueEntryNumber}/${pendingQueueEntries.length}: ${items.length} file${items.length === 1 ? "" : "s"}`,
                    })

                    const result = await saveAndInsertSamples(items, {
                        insertTarget: queueEntry.insertTarget,
                        onProgress: (progress) => {
                            const isSaving = progress.phase === "saving"
                            queueEntry.statusDetail = `${isSaving ? "Caching" : "Inserting"} ${progress.current}/${progress.total}...`
                            updateJob(jobId, {
                                current: processedEntryCount,
                                detail: `${isSaving ? "Caching" : "Inserting"} queue item ${queueEntryNumber}/${pendingQueueEntries.length} (${progress.current}/${progress.total}): ${progress.sampleAsset.name}`,
                                operation: isSaving ? "cache" : "insert",
                                paths: insertedPaths,
                                total: pendingQueueEntries.length,
                            })
                        },
                        signal: abortController.signal,
                    })
                    throwIfAborted(abortController.signal)

                    queueEntry.insertedCount =
                        insertedCountBeforeRetry + result.insertedPaths.length
                    insertedPaths.push(...result.insertedPaths)

                    if (result.failedSamples.length > 0) {
                        queueEntry.failedSamples =
                            createFailedQueueSampleSnapshots(result.failedSamples)
                        queueEntry.status = "failed"
                        queueEntry.statusDetail = retryingFailedSamples
                            ? result.insertedPaths.length > 0
                                ? `Recovered ${result.insertedPaths.length} of ${items.length} failed files.`
                                : "Failed samples still could not be inserted."
                            : result.insertedPaths.length > 0
                              ? `Inserted ${result.insertedPaths.length} of ${items.length} queued files.`
                              : "No queued files were inserted."
                        const firstFailure = formatFirstFailure(
                            result.failedSamples,
                        )
                        queueEntry.error =
                            result.insertedPaths.length > 0
                                ? `${result.failedSamples.length} file${result.failedSamples.length === 1 ? "" : "s"} failed during save or insert.${firstFailure ? ` First error: ${firstFailure}` : ""}`
                                : `Failed to add any of the ${items.length} queued files to the track.${firstFailure ? ` First error: ${firstFailure}` : ""}`
                        failedEntryCount += 1
                        processedEntryCount += 1
                        persistImportQueueStateSoon()
                        updateJob(jobId, {
                            current: processedEntryCount,
                            detail: retryingFailedSamples
                                ? `Queue item ${queueEntryNumber}/${pendingQueueEntries.length} still has ${result.failedSamples.length} failed sample${result.failedSamples.length === 1 ? "" : "s"}.`
                                : `Queue item ${queueEntryNumber}/${pendingQueueEntries.length} failed.`,
                            failedCount: failedEntryCount,
                            paths: insertedPaths,
                        })
                        continue
                    }

                    queueEntry.failedSamples = []
                    queueEntry.status = "done"
                    queueEntry.statusDetail = retryingFailedSamples
                        ? `Recovered ${result.insertedPaths.length} failed file${result.insertedPaths.length === 1 ? "" : "s"} for ${describeQueueEntryTarget(queueEntry)}.`
                        : `Inserted ${result.insertedPaths.length} file${result.insertedPaths.length === 1 ? "" : "s"} for ${describeQueueEntryTarget(queueEntry)}.`
                    completedEntryCount += 1
                    processedEntryCount += 1
                    persistImportQueueStateSoon()
                    updateJob(jobId, {
                        current: processedEntryCount,
                        detail: `Queue item ${queueEntryNumber}/${pendingQueueEntries.length} finished.`,
                        paths: insertedPaths,
                    })
                } catch (error) {
                    if (isCancelledError(error)) {
                        queueEntry.status = "cancelled"
                        queueEntry.statusDetail = "Cancelled before finishing."
                        queueEntry.error = ""
                        queueMessage = "Queue cancelled."
                        queueError = ""
                        persistImportQueueStateSoon()
                        cancelJob(jobId, {
                            current: processedEntryCount,
                            detail: "Queue cancelled.",
                            failedCount: failedEntryCount,
                            paths: insertedPaths,
                        })
                        break
                    }

                    console.error("Queued import item failed", queueEntry.id, error)
                    queueEntry.status = "failed"
                    queueEntry.statusDetail = "Queued import failed."
                    queueEntry.error =
                        error instanceof Error ? error.message : String(error)
                    if (!retryingFailedSamples) {
                        queueEntry.failedSamples = []
                    }
                    failedEntryCount += 1
                    processedEntryCount += 1
                    persistImportQueueStateSoon()
                    updateJob(jobId, {
                        current: processedEntryCount,
                        detail: `Queue item ${queueEntryNumber}/${pendingQueueEntries.length} failed.`,
                        failedCount: failedEntryCount,
                        paths: insertedPaths,
                    })
                }
            }

            if (!abortController.signal.aborted) {
                queueMessage = `Queue finished: ${completedEntryCount} item${completedEntryCount === 1 ? "" : "s"} completed.`
                queueError =
                    failedEntryCount > 0
                        ? `${failedEntryCount} queue item${failedEntryCount === 1 ? "" : "s"} failed.`
                        : ""

                if (failedEntryCount > 0) {
                    failJob(jobId, queueError, {
                        current: pendingQueueEntries.length,
                        detail: `Queue finished with ${failedEntryCount} failed item${failedEntryCount === 1 ? "" : "s"}.`,
                        failedCount: failedEntryCount,
                        paths: insertedPaths,
                        total: pendingQueueEntries.length,
                    })
                } else {
                    completeJob(jobId, {
                        current: pendingQueueEntries.length,
                        detail: `Queue finished: ${completedEntryCount} item${completedEntryCount === 1 ? "" : "s"} completed.`,
                        operation: "insert",
                        paths: insertedPaths,
                        total: pendingQueueEntries.length,
                    })
                }
                persistImportQueueStateSoon()
            }
        } catch (error) {
            if (isCancelledError(error)) {
                queueMessage = "Queue cancelled."
                queueError = ""
                persistImportQueueStateSoon()
                cancelJob(jobId, {
                    detail: "Queue cancelled.",
                })
                return
            }

            console.error("Import queue failed", error)
            queueMessage = ""
            queueError = error instanceof Error ? error.message : String(error)
            failJob(jobId, queueError)
        } finally {
            queueBusy = false
            queueAbortController = null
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

    const cancelBatchDownload = () => {
        if (batchDownloadAbortController) {
            batchDownloadMessage = "Cancelling download..."
            batchDownloadError = ""
            batchDownloadAbortController.abort()
        }
    }

    const cancelBulkImport = () => {
        if (bulkImportAbortController) {
            bulkImportStatus = "Cancelling import..."
            bulkImportError = ""
            bulkImportAbortController.abort()
        }
    }

    const cancelImportQueue = () => {
        if (queueAbortController) {
            queueMessage = "Cancelling queue..."
            queueError = ""
            queueAbortController.abort()
        }
    }

    const downloadSamples = async (samplesToDownload: SampleAsset[]) => {
        if (downloadsBusy || samplesToDownload.length === 0) {
            return
        }

        const retry = () => {
            void downloadSamples(samplesToDownload)
        }

        if (!isSamplesDirValid()) {
            batchDownloadMessage = ""
            batchDownloadError =
                "Choose a valid Samples Directory before downloading."
            createPreflightFailureJob(
                "download",
                "Download selected",
                batchDownloadError,
                retry,
            )
            settingsDialog.open = true
            return
        }

        const abortController = new AbortController()
        const jobId = createJob({
            cancel: () => abortController.abort(),
            detail: config.skip_downloaded_samples
                ? "Checking downloaded manifest..."
                : "Preparing selected files...",
            operation: "download",
            retry,
            title: `Download ${samplesToDownload.length} selected file${samplesToDownload.length === 1 ? "" : "s"}`,
            total: samplesToDownload.length,
        })

        batchDownloadAbortController = abortController
        batchDownloading = true
        batchDownloadMessage = ""
        batchDownloadError = ""
        loading.setCursor(true)

        try {
            const result = await saveSamples(samplesToDownload, {
                onProgress: (progress) => {
                    updateJob(jobId, {
                        current: progress.current,
                        detail: `Caching ${progress.current}/${progress.total}: ${progress.sampleAsset.name}`,
                        operation: "cache",
                        total: progress.total,
                    })
                },
                skipDownloaded: config.skip_downloaded_samples,
                signal: abortController.signal,
            })
            throwIfAborted(abortController.signal)

            if (result.savedPaths.length > 0 || result.skippedSamples.length > 0) {
                batchDownloadMessage = createSavedDetail(
                    result.savedPaths.length,
                    result.skippedSamples.length,
                )
            }

            const finishedCount =
                result.savedPaths.length +
                result.skippedSamples.length +
                result.failedSamples.length
            const availablePaths = [
                ...result.savedPaths,
                ...result.skippedPaths,
            ]

            if (result.failedSamples.length > 0) {
                batchDownloadError =
                    result.savedPaths.length > 0
                        ? `${result.failedSamples.length} file${result.failedSamples.length === 1 ? "" : "s"} failed. Check console for details.`
                        : `Couldn't save any of the ${samplesToDownload.length} selected files.`
                failJob(jobId, batchDownloadError, {
                    current: finishedCount,
                    detail: createSavedDetail(
                        result.savedPaths.length,
                        result.skippedSamples.length,
                    ),
                    failedCount: result.failedSamples.length,
                    paths: availablePaths,
                    skippedCount: result.skippedSamples.length,
                    total: samplesToDownload.length,
                })
                return
            }

            completeJob(jobId, {
                current: samplesToDownload.length,
                detail: createSavedDetail(
                    result.savedPaths.length,
                    result.skippedSamples.length,
                ),
                operation: "download",
                paths: availablePaths,
                skippedCount: result.skippedSamples.length,
                total: samplesToDownload.length,
            })
            clearDownloadSelection()
        } catch (error) {
            if (isCancelledError(error)) {
                batchDownloadMessage = "Download cancelled."
                batchDownloadError = ""
                cancelJob(jobId, {
                    detail: "Download cancelled.",
                })
                return
            }

            console.error("Failed to download selected samples", error)
            batchDownloadMessage = ""
            batchDownloadError =
                error instanceof Error ? error.message : String(error)
            failJob(jobId, batchDownloadError)
        } finally {
            batchDownloading = false
            batchDownloadAbortController = null
            loading.setCursor(false)
        }
    }

    const downloadSelectedSamples = async () => {
        await downloadSamples([...selectedDownloadSamples])
    }

    const runBulkImportRequest = async (request: BulkImportRequest) => {
        if (downloadsBusy) {
            return
        }

        const abortController = new AbortController()
        const retry = () => {
            void runBulkImportRequest(request)
        }
        const jobId = createJob({
            cancel: () => abortController.abort(),
            detail: "Collecting matching samples...",
            operation: "import",
            retry,
            title: `Add first ${request.requestedCount} to track`,
            total: request.requestedCount,
        })

        bulkImportAbortController = abortController
        bulkImporting = true
        bulkImportError = ""
        bulkImportStatus = "Collecting matching samples..."
        loading.setCursor(true)

        try {
            const { items } = await collectSampleAssetsForQuery(
                request.querySnapshot,
                request.requestedCount,
                {
                    onProgress: ({
                        collected,
                        page,
                        requested,
                        totalPages,
                    }) => {
                        const collectedCount = Math.min(collected, requested)
                        bulkImportStatus = `Collected ${collectedCount}/${requested} matching samples (page ${page}/${totalPages}).`
                        updateJob(jobId, {
                            current: collectedCount,
                            detail: bulkImportStatus,
                            operation: "import",
                            total: requested,
                        })
                    },
                    signal: abortController.signal,
                },
            )
            throwIfAborted(abortController.signal)

            if (items.length === 0) {
                bulkImportStatus = ""
                bulkImportError =
                    "No matching samples were found for the current filters."
                failJob(jobId, bulkImportError, {
                    current: 0,
                    detail: "No matching samples found.",
                    total: request.requestedCount,
                })
                return
            }

            const effectiveCount = items.length
            bulkImportStatus =
                effectiveCount < request.requestedCount
                    ? `Found ${effectiveCount} matching files. Importing all available results...`
                    : `Found ${effectiveCount} matching files. Saving and inserting...`
            updateJob(jobId, {
                detail: bulkImportStatus,
                operation: "import",
                total: effectiveCount,
            })

            const result = await saveAndInsertSamples(items, {
                insertTarget: request.insertTarget,
                onProgress: ({ current, phase, sampleAsset, total }) => {
                    bulkImportStatus =
                        phase === "saving"
                            ? `Prepared ${current}/${total}: ${sampleAsset.name}`
                            : `Inserting ${current}/${total}: ${sampleAsset.name}`
                    updateProcessingJobProgress(jobId, {
                        current,
                        phase,
                        sampleAsset,
                        total,
                    })
                },
                signal: abortController.signal,
            })
            throwIfAborted(abortController.signal)

            if (result.insertedPaths.length > 0) {
                bulkImportStatus =
                    result.insertedPaths.length === effectiveCount
                        ? `Inserted ${result.insertedPaths.length} file${result.insertedPaths.length === 1 ? "" : "s"} to the track.`
                        : `Inserted ${result.insertedPaths.length} of ${effectiveCount} files to the track.`
            }

            if (result.failedSamples.length > 0) {
                const firstFailure = formatFirstFailure(result.failedSamples)
                bulkImportError =
                    result.insertedPaths.length > 0
                        ? `${result.failedSamples.length} file${result.failedSamples.length === 1 ? "" : "s"} failed during save or insert.${firstFailure ? ` First error: ${firstFailure}` : ""}`
                        : `Failed to add any of the ${effectiveCount} matching files to the track.${firstFailure ? ` First error: ${firstFailure}` : ""}`
                failJob(jobId, bulkImportError, {
                    current:
                        result.insertedPaths.length +
                        result.failedSamples.length,
                    detail:
                        result.insertedPaths.length > 0
                            ? `Inserted ${result.insertedPaths.length} of ${effectiveCount} files.`
                            : "No matching files were inserted.",
                    failedCount: result.failedSamples.length,
                    operation: "insert",
                    paths: result.insertedPaths,
                    total: effectiveCount,
                })
                return
            }

            completeJob(jobId, {
                current: effectiveCount,
                detail: `Inserted ${result.insertedPaths.length} file${result.insertedPaths.length === 1 ? "" : "s"} to the track.`,
                operation: "insert",
                paths: result.insertedPaths,
                total: effectiveCount,
            })
        } catch (error) {
            if (isCancelledError(error)) {
                bulkImportStatus = "Import cancelled."
                bulkImportError = ""
                cancelJob(jobId, {
                    detail: "Import cancelled.",
                })
                return
            }

            console.error("Bulk import to track failed", error)
            bulkImportStatus = ""
            bulkImportError =
                error instanceof Error ? error.message : String(error)
            failJob(jobId, bulkImportError)
        } finally {
            bulkImporting = false
            bulkImportAbortController = null
            loading.setCursor(false)
        }
    }

    const importMatchingSamplesToTrack = async () => {
        if (downloadsBusy) {
            return
        }

        const retry = () => {
            void importMatchingSamplesToTrack()
        }

        if (!bridgeReady) {
            bulkImportStatus = ""
            bulkImportError =
                "Bulk import to track is only available inside the REAPER WebView."
            createPreflightFailureJob(
                "import",
                "Add first N to track",
                bulkImportError,
                retry,
            )
            return
        }

        if (!isSamplesDirValid()) {
            bulkImportStatus = ""
            bulkImportError =
                "Choose a valid Samples Directory before importing to the track."
            createPreflightFailureJob(
                "import",
                "Add first N to track",
                bulkImportError,
                retry,
            )
            settingsDialog.open = true
            return
        }

        let requestedCount = 0
        let insertTarget: SplicerrInsertTarget

        try {
            requestedCount = parseBulkImportCount()
            bulkImportCountInput = requestedCount.toString()
            insertTarget = await captureRequiredInsertTarget()
        } catch (error) {
            bulkImportStatus = ""
            bulkImportError =
                error instanceof Error ? error.message : String(error)
            createPreflightFailureJob(
                "import",
                "Add first N to track",
                bulkImportError,
                retry,
            )
            return
        }

        await runBulkImportRequest({
            insertTarget,
            querySnapshot: createAssetQuerySnapshot(),
            requestedCount,
        })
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
                console.log("╤А╤ЯтАЬ╤У End of list reached, loading more assets")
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
                try {
                    importQueue = await loadPersistentImportQueue()
                    importQueuePersistenceReady = true
                    if (importQueue.length > 0) {
                        queueMessage = `Restored ${importQueue.length} queue item${importQueue.length === 1 ? "" : "s"}.`
                        persistImportQueueStateSoon()
                    }
                } catch (error) {
                    importQueuePersistenceReady = true
                    console.error("Failed to restore import queue", error)
                    queuePersistenceError =
                        error instanceof Error
                            ? error.message
                            : String(error)
                }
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

<main
    class="flex size-full min-h-0 flex-col overflow-hidden"
    data-splicerr-page="browser"
>
    <div
        class="flex max-h-[58vh] shrink-0 flex-col gap-4 overflow-y-auto overscroll-contain p-4 pr-2"
    >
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
                            {@const positiveActive = dataStore.tags.includes(
                                tag.tag.uuid
                            )}
                            {@const negativeActive = dataStore.excluded_tags.includes(
                                tag.tag.uuid
                            )}
                            <div class="flex shrink-0 items-center gap-0.5">
                                <TagBadge
                                    label={negativeActive
                                        ? `-${tag.tag.label}`
                                        : tag.tag.label}
                                    count={tag.count}
                                    active={positiveActive || negativeActive}
                                    tone={negativeActive ? "negative" : "default"}
                                    onclick={() => {
                                        togglePositiveTag(tag.tag.uuid)
                                    }}
                                />
                                <Button
                                    variant={negativeActive ? "outline" : "ghost"}
                                    size="icon"
                                    class={cn(
                                        "size-6 rounded-md",
                                        negativeActive &&
                                            "border-warn/40 bg-warn/10 text-warn hover:bg-warn/20 hover:text-warn",
                                    )}
                                    title={`Exclude ${tag.tag.label}`}
                                    aria-label={`Exclude ${tag.tag.label}`}
                                    onclick={() => {
                                        toggleNegativeTag(tag.tag.uuid)
                                    }}
                                >
                                    <Minus />
                                </Button>
                            </div>
                        {/each}
                    </div>
                </div>
                <div class="flex shrink-0 items-center gap-2">
                    {#if hasActiveTagFilters}
                        <Button
                            variant="outline"
                            size="sm"
                            onclick={resetTagFilters}
                            class="h-6 px-2 text-xs text-muted-foreground"
                        >
                            Reset tags
                        </Button>
                    {/if}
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
                        class="h-6 px-5 text-muted-foreground"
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
        </div>

        <section class="flex flex-col gap-3">
            <div class="flex flex-wrap items-start justify-between gap-3 rounded-lg border p-3">
                <div class="min-w-40 flex-1">
                    <div class="flex flex-wrap items-center gap-2">
                        <div class="text-sm font-medium">
                            Batch / Presets / Queue
                        </div>
                        {#if importQueue.length > 0}
                            <span class="text-xs text-muted-foreground">
                                {importQueue.length} queued
                            </span>
                        {/if}
                        {#if bulkImporting || queueBusy || queuePresetBusy}
                            <span class="text-xs text-muted-foreground">
                                active
                            </span>
                        {/if}
                    </div>
                    <p class="text-xs text-muted-foreground">
                        Batch import, portable presets and persistent queue
                        snapshots.
                    </p>
                    {#if !queueToolsExpanded && (bulkImportStatus || queueMessage)}
                        <p class="mt-1 text-xs text-muted-foreground">
                            {bulkImportStatus || queueMessage}
                        </p>
                    {/if}
                    {#if !queueToolsExpanded && (bulkImportError || queueError)}
                        <p class="mt-1 text-xs text-warn">
                            {bulkImportError || queueError}
                        </p>
                    {/if}
                </div>
                <Button
                    variant="outline"
                    size="icon"
                    title={queueToolsExpanded
                        ? "Collapse batch and queue"
                        : "Expand batch and queue"}
                    aria-label={queueToolsExpanded
                        ? "Collapse batch and queue"
                        : "Expand batch and queue"}
                    onclick={() => {
                        queueToolsExpanded = !queueToolsExpanded
                    }}
                >
                    <ChevronDown
                        class={cn(
                            "transition-transform",
                            queueToolsExpanded ? "rotate-180" : "",
                        )}
                    />
                </Button>
            </div>

            {#if queueToolsExpanded}
                <div class="flex flex-col gap-3">
        <section class="flex flex-col gap-3 rounded-lg border p-3">
            <div class="flex flex-wrap items-start justify-between gap-3">
                <div class="min-w-40 flex-1">
                    <div class="text-sm font-medium">Bulk Add To Track</div>
                    <p class="text-xs text-muted-foreground">
                        Uses the current search, active tags, category, BPM/key
                        and sort order.
                    </p>
                    {#if bulkImportStatus}
                        <p class="mt-1 text-xs text-muted-foreground">
                            {bulkImportStatus}
                        </p>
                    {/if}
                    {#if bulkImportError}
                        <p class="mt-1 text-xs text-warn">{bulkImportError}</p>
                    {/if}
                </div>
                <Button
                    variant="outline"
                    size="icon"
                    title={bulkToolsExpanded
                        ? "Collapse bulk tools"
                        : "Expand bulk tools"}
                    aria-label={bulkToolsExpanded
                        ? "Collapse bulk tools"
                        : "Expand bulk tools"}
                    onclick={() => {
                        bulkToolsExpanded = !bulkToolsExpanded
                    }}
                >
                    <ChevronDown
                        class={cn(
                            "transition-transform",
                            bulkToolsExpanded ? "rotate-180" : "",
                        )}
                    />
                </Button>
            </div>

            {#if bulkToolsExpanded}
                <div class="flex flex-wrap items-end gap-3">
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
                        {#if bulkImporting}
                            <Button
                                variant="destructive"
                                onclick={cancelBulkImport}
                            >
                                <X />
                                Cancel
                            </Button>
                        {/if}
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
            {:else}
                <div class="flex flex-wrap gap-2">
                    <Button
                        variant="outline"
                        size="sm"
                        onclick={() => {
                            bulkToolsExpanded = true
                        }}
                    >
                        <Download />
                        Open bulk tools
                    </Button>
                    {#if bulkImporting}
                    <Button
                        variant="destructive"
                        size="sm"
                        onclick={cancelBulkImport}
                    >
                        <X />
                        Cancel
                    </Button>
                    {/if}
                </div>
            {/if}
        </section>

        <section class="flex flex-col gap-3 rounded-lg border p-3">
            <input
                bind:this={queuePresetInputRef}
                class="hidden"
                type="file"
                accept=".json,application/json"
                onchange={(event) => {
                    const input = event.currentTarget
                    void importQueuePresetFile(input.files?.[0] ?? null)
                }}
            />
            <div class="flex flex-wrap items-start justify-between gap-3">
                <div class="min-w-40 flex-1">
                    <div class="flex flex-wrap items-center gap-2">
                        <div class="text-sm font-medium">Persistent Queue</div>
                        {#if importQueue.length > 0}
                            <span class="text-xs text-muted-foreground">
                                {importQueue.length} item{importQueue.length ===
                                1
                                    ? ""
                                    : "s"}
                            </span>
                        {/if}
                    </div>
                    <p class="text-xs text-muted-foreground">
                        Each queue item snapshots the current filters, selected
                        REAPER track and edit cursor. Presets keep filters,
                        count and track layout, then create local tracks on
                        import.
                    </p>
                    {#if queuePersistenceError}
                        <p class="mt-1 text-xs text-warn">
                            {queuePersistenceError}
                        </p>
                    {/if}
                    {#if queueMessage}
                        <p class="mt-1 text-xs text-muted-foreground">
                            {queueMessage}
                        </p>
                    {/if}
                    {#if queueError}
                        <p class="mt-1 text-xs text-warn">{queueError}</p>
                    {/if}
                </div>
                <div class="flex flex-wrap items-center gap-2">
                    <Button
                        variant="outline"
                        size="sm"
                        onclick={() => queuePresetInputRef?.click()}
                        disabled={downloadsBusy || queuePresetBusy}
                    >
                        {#if queuePresetBusy}
                            <LoaderCircle class="animate-spin" />
                            Importing...
                        {:else}
                            <FileUp />
                            Import preset
                        {/if}
                    </Button>
                    {#if importQueue.length > 0}
                        <Button
                            variant="outline"
                            size="sm"
                            onclick={exportImportQueuePreset}
                            disabled={downloadsBusy || queuePresetBusy}
                        >
                            <FileDown />
                            Export preset
                        </Button>
                        <Button
                            variant="outline"
                            size="sm"
                            onclick={clearImportQueue}
                            disabled={downloadsBusy || queuePresetBusy}
                        >
                            Clear queue
                        </Button>
                        {#if failedQueueSampleCount > 0}
                            <Button
                                variant="outline"
                                size="sm"
                                onclick={() => {
                                    void retryFailedQueueSamples()
                                }}
                                disabled={downloadsBusy || queuePresetBusy}
                            >
                                Retry failed samples
                            </Button>
                        {/if}
                        {#if failedQueueEntryCount > 0}
                            <Button
                                variant="outline"
                                size="sm"
                                onclick={() => {
                                    void retryFailedQueueEntries()
                                }}
                                disabled={downloadsBusy || queuePresetBusy}
                            >
                                Retry failed items
                            </Button>
                        {/if}
                        <Button
                            size="sm"
                            onclick={() => {
                                void runImportQueue()
                            }}
                            disabled={downloadsBusy ||
                                queuePresetBusy ||
                                pendingQueueEntryCount === 0}
                        >
                            {#if queueBusy}
                                <LoaderCircle class="animate-spin" />
                                Running...
                            {:else}
                                Run queue
                            {/if}
                        </Button>
                        {#if queueBusy}
                            <Button
                                variant="destructive"
                                size="sm"
                                onclick={cancelImportQueue}
                            >
                                <X />
                                Cancel
                            </Button>
                        {/if}
                    {/if}
                    <Button
                        variant="outline"
                        size="icon"
                        title={queuePanelExpanded
                            ? "Collapse queue"
                            : "Expand queue"}
                        aria-label={queuePanelExpanded
                            ? "Collapse queue"
                            : "Expand queue"}
                        onclick={() => {
                            queuePanelExpanded = !queuePanelExpanded
                        }}
                    >
                        <ChevronDown
                            class={cn(
                                "transition-transform",
                                queuePanelExpanded ? "rotate-180" : "",
                            )}
                        />
                    </Button>
                </div>
            </div>

            {#if queuePanelExpanded}
                {#if importQueue.length === 0}
                    <p class="text-xs text-muted-foreground">
                        No queued jobs yet.
                    </p>
                {:else}
                    <div class="flex max-h-72 flex-col gap-2 overflow-y-auto pr-1">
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
                                        {#if queueEntry.failedSamples.length > 0}
                                            <p class="text-xs text-muted-foreground">
                                                Failed samples: {queueEntry
                                                    .failedSamples.length}
                                            </p>
                                        {/if}
                                        <p class="text-xs text-muted-foreground">
                                            Tags: {describeTagIds(
                                                queueEntry.querySnapshot.tags,
                                                queueEntry.querySnapshot
                                                    .tag_labels,
                                            )}
                                        </p>
                                        <p class="text-xs text-muted-foreground">
                                            Negative: {describeTagIds(
                                                queueEntry.querySnapshot
                                                    .excluded_tags,
                                                queueEntry.querySnapshot
                                                    .tag_labels,
                                            )}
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
                                        {#if queueEntry.failedSamples.length > 0}
                                            <Button
                                                variant="outline"
                                                size="sm"
                                                onclick={() => {
                                                    void retryFailedQueueSamples([
                                                        queueEntry.id,
                                                    ])
                                                }}
                                                disabled={downloadsBusy ||
                                                    queuePresetBusy}
                                            >
                                                Retry samples
                                            </Button>
                                        {/if}
                                        <Button
                                            variant="outline"
                                            size="sm"
                                            onclick={() => {
                                                if (
                                                    editQueueEntryId ===
                                                    queueEntry.id
                                                ) {
                                                    closeQueueEditor()
                                                } else {
                                                    editQueueEntry(queueEntry)
                                                }
                                            }}
                                            disabled={queueBusy}
                                        >
                                            {editQueueEntryId === queueEntry.id
                                                ? "Close"
                                                : "Edit"}
                                        </Button>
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
                                {#if editQueueEntryId === queueEntry.id && queueEditDraft}
                                    <div class="mt-3 border-t pt-3">
                                        <div class="grid gap-3 md:grid-cols-2 xl:grid-cols-4">
                                            <label class="flex flex-col gap-1 text-xs text-muted-foreground">
                                                Title
                                                <Input
                                                    bind:value={queueEditDraft.title}
                                                    disabled={queueBusy}
                                                />
                                            </label>
                                            <label class="flex flex-col gap-1 text-xs text-muted-foreground">
                                                File count
                                                <Input
                                                    type="number"
                                                    min={1}
                                                    max={MAX_BULK_IMPORT_COUNT}
                                                    step={1}
                                                    bind:value={queueEditDraft.count}
                                                    disabled={queueBusy}
                                                />
                                            </label>
                                            <label class="flex flex-col gap-1 text-xs text-muted-foreground md:col-span-2">
                                                Search query
                                                <Input
                                                    bind:value={queueEditDraft.query}
                                                    disabled={queueBusy}
                                                />
                                            </label>
                                            <label class="flex flex-col gap-1 text-xs text-muted-foreground">
                                                Category
                                                <select
                                                    class="h-10 rounded-md border bg-background px-3 text-sm text-foreground"
                                                    bind:value={queueEditDraft.asset_category_slug}
                                                    disabled={queueBusy}
                                                >
                                                    <option value="">Any</option>
                                                    {#each QUEUE_CATEGORY_OPTIONS as category}
                                                        <option value={category}>
                                                            {category}
                                                        </option>
                                                    {/each}
                                                </select>
                                            </label>
                                            <label class="flex flex-col gap-1 text-xs text-muted-foreground">
                                                Sort
                                                <select
                                                    class="h-10 rounded-md border bg-background px-3 text-sm text-foreground"
                                                    bind:value={queueEditDraft.sort}
                                                    disabled={queueBusy}
                                                >
                                                    {#each QUEUE_SORT_OPTIONS as sort}
                                                        <option value={sort}>
                                                            {sort}
                                                        </option>
                                                    {/each}
                                                </select>
                                            </label>
                                            <label class="flex flex-col gap-1 text-xs text-muted-foreground">
                                                Order
                                                <select
                                                    class="h-10 rounded-md border bg-background px-3 text-sm text-foreground"
                                                    bind:value={queueEditDraft.order}
                                                    disabled={queueBusy}
                                                >
                                                    {#each QUEUE_ORDER_OPTIONS as order}
                                                        <option value={order}>
                                                            {order}
                                                        </option>
                                                    {/each}
                                                </select>
                                            </label>
                                            <label class="flex flex-col gap-1 text-xs text-muted-foreground">
                                                Random seed
                                                <Input
                                                    bind:value={queueEditDraft.random_seed}
                                                    disabled={queueBusy}
                                                />
                                            </label>
                                            <label class="flex flex-col gap-1 text-xs text-muted-foreground">
                                                BPM
                                                <Input
                                                    bind:value={queueEditDraft.bpm}
                                                    disabled={queueBusy}
                                                />
                                            </label>
                                            <label class="flex flex-col gap-1 text-xs text-muted-foreground">
                                                Min BPM
                                                <Input
                                                    type="number"
                                                    min={0}
                                                    step={1}
                                                    bind:value={queueEditDraft.min_bpm}
                                                    disabled={queueBusy}
                                                />
                                            </label>
                                            <label class="flex flex-col gap-1 text-xs text-muted-foreground">
                                                Max BPM
                                                <Input
                                                    type="number"
                                                    min={0}
                                                    step={1}
                                                    bind:value={queueEditDraft.max_bpm}
                                                    disabled={queueBusy}
                                                />
                                            </label>
                                            <label class="flex flex-col gap-1 text-xs text-muted-foreground">
                                                Key
                                                <select
                                                    class="h-10 rounded-md border bg-background px-3 text-sm text-foreground"
                                                    bind:value={queueEditDraft.key}
                                                    disabled={queueBusy}
                                                >
                                                    <option value="">Any</option>
                                                    {#each availableKeys as key}
                                                        <option value={key}>
                                                            {key}
                                                        </option>
                                                    {/each}
                                                </select>
                                            </label>
                                            <label class="flex flex-col gap-1 text-xs text-muted-foreground">
                                                Chord
                                                <select
                                                    class="h-10 rounded-md border bg-background px-3 text-sm text-foreground"
                                                    bind:value={queueEditDraft.chord_type}
                                                    disabled={queueBusy}
                                                >
                                                    <option value="">Any</option>
                                                    {#each availableChordTypes as chordType}
                                                        <option value={chordType}>
                                                            {chordType}
                                                        </option>
                                                    {/each}
                                                </select>
                                            </label>
                                        </div>
                                        <div class="mt-3">
                                            <QueueTagFilter
                                                availableTags={createQueueTagOptions(
                                                    queueEditDraft,
                                                )}
                                                loading={queueTagOptionsLoadingId ===
                                                    queueEditDraft.id}
                                                loadError={queueTagOptionsErrorByEntryId[
                                                    queueEditDraft.id
                                                ] ?? ""}
                                                positiveTagIds={queueEditDraft.tags}
                                                negativeTagIds={queueEditDraft.excluded_tags}
                                                tagLabels={queueEditDraft.tagLabels}
                                                disabled={queueBusy}
                                                onrefresh={() => {
                                                    void loadQueueTagOptionsForDraft(
                                                        queueEditDraft,
                                                    )
                                                }}
                                                onupdate={(update) => {
                                                    const draft = queueEditDraft
                                                    if (!draft) {
                                                        return
                                                    }

                                                    queueEditDraft = {
                                                        ...draft,
                                                        excluded_tags:
                                                            update.negativeTagIds,
                                                        tagLabels:
                                                            update.tagLabels,
                                                        tags: update.positiveTagIds,
                                                    }
                                                }}
                                            />
                                        </div>
                                        <div class="mt-3 flex flex-wrap items-center justify-between gap-3">
                                            <p class="min-w-0 text-xs text-muted-foreground">
                                                {describeInsertTarget(
                                                    queueEditDraft.insertTarget,
                                                )}
                                            </p>
                                            <div class="flex flex-wrap gap-2">
                                                <Button
                                                    variant="outline"
                                                    size="sm"
                                                    onclick={() => {
                                                        void useSelectedTrackForQueueDraft()
                                                    }}
                                                    disabled={queueBusy ||
                                                        !bridgeReady}
                                                >
                                                    Use selected track
                                                </Button>
                                                <Button
                                                    variant="outline"
                                                    size="sm"
                                                    onclick={closeQueueEditor}
                                                    disabled={queueBusy}
                                                >
                                                    Cancel
                                                </Button>
                                                <Button
                                                    size="sm"
                                                    onclick={saveQueueEntryEdit}
                                                    disabled={queueBusy}
                                                >
                                                    Save queue
                                                </Button>
                                            </div>
                                        </div>
                                        {#if queueEditError}
                                            <p class="mt-2 text-xs text-warn">
                                                {queueEditError}
                                            </p>
                                        {/if}
                                    </div>
                                {/if}
                            </div>
                        {/each}
                    </div>
                {/if}
            {/if}
        </section>
                </div>
            {/if}
        </section>

        <JobCenter />

        <div class="flex flex-wrap justify-between items-end gap-2">
            <div class="flex flex-wrap items-center gap-x-2 gap-y-1 text-xs">
                <span class="text-muted-foreground">
                    {dataStore.total_records.toLocaleString()} results
                </span>
                {#if downloadSelectedSampleIds.length > 0}
                    <span class="text-muted-foreground">|</span>
                    <span class="text-muted-foreground">
                        {downloadSelectedSampleIds.length} selected
                    </span>
                {/if}
            </div>
            <div class="flex flex-wrap items-center gap-2">
                {#if downloadSelectedSampleIds.length > 0}
                    <label
                        class="flex items-center gap-2 text-xs text-muted-foreground"
                    >
                        <Checkbox
                            checked={config.skip_downloaded_samples}
                            disabled={downloadsBusy}
                            aria-label="Ignore already downloaded samples"
                            onclick={() => {
                                config.skip_downloaded_samples =
                                    !config.skip_downloaded_samples
                                void saveConfig()
                            }}
                        />
                        Ignore downloaded
                    </label>
                    <Button
                        variant="outline"
                        size="sm"
                        onclick={clearDownloadSelection}
                        disabled={downloadsBusy}
                    >
                        Clear
                    </Button>
                    {#if batchDownloading}
                        <Button
                            variant="destructive"
                            size="sm"
                            onclick={cancelBatchDownload}
                        >
                            <X />
                            Cancel
                        </Button>
                    {:else}
                        <Button
                            size="sm"
                            onclick={() => {
                                void downloadSelectedSamples()
                            }}
                            disabled={downloadsBusy}
                        >
                            <Download />
                            Download selected
                        </Button>
                    {/if}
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
        class="min-h-0 flex-grow px-4 before:content-[''] before:absolute before:inset-x-0 before:top-0 before:h-4 before:bg-gradient-to-t before:from-transparent before:to-background before:pointer-events-none after:content-[''] after:absolute after:inset-x-0 after:bottom-0 after:h-4 after:bg-gradient-to-b after:from-transparent after:to-background after:pointer-events-none"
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
