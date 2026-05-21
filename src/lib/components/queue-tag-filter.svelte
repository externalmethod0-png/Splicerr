<script lang="ts" module>
    export interface QueueTagOption {
        count?: number
        id: string
        label: string
    }

    export interface QueueTagFilterUpdate {
        negativeTagIds: string[]
        positiveTagIds: string[]
        tagLabels: Record<string, string>
    }
</script>

<script lang="ts">
    import ChevronDown from "lucide-svelte/icons/chevron-down"
    import LoaderCircle from "lucide-svelte/icons/loader-circle"
    import Minus from "lucide-svelte/icons/minus"
    import RotateCcw from "lucide-svelte/icons/rotate-ccw"
    import X from "lucide-svelte/icons/x"
    import Button from "$lib/components/ui/button/button.svelte"
    import { cn } from "$lib/utils"

    let {
        availableTags = [],
        disabled = false,
        loadError = "",
        loading = false,
        negativeTagIds = [],
        onrefresh,
        onupdate,
        positiveTagIds = [],
        tagLabels = {},
    }: {
        availableTags?: QueueTagOption[]
        disabled?: boolean
        loadError?: string
        loading?: boolean
        negativeTagIds?: string[]
        onrefresh?: () => void
        onupdate: (update: QueueTagFilterUpdate) => void
        positiveTagIds?: string[]
        tagLabels?: Record<string, string>
    } = $props()

    let expanded = $state(false)

    const hasActiveTags = () =>
        positiveTagIds.length > 0 || negativeTagIds.length > 0

    const labelFor = (tagId: string) => tagLabels[tagId] || tagId

    const rememberLabel = (tagLabels: Record<string, string>, tag: QueueTagOption) => ({
        ...tagLabels,
        [tag.id]: tag.label || tag.id,
    })

    const createOptionMap = () => {
        const tagMap = new Map<string, QueueTagOption>()

        availableTags.forEach((tag) => {
            tagMap.set(tag.id, {
                count: tag.count,
                id: tag.id,
                label: tag.label || tag.id,
            })
        })

        ;[...positiveTagIds, ...negativeTagIds].forEach((tagId) => {
            if (!tagMap.has(tagId)) {
                tagMap.set(tagId, {
                    id: tagId,
                    label: labelFor(tagId),
                })
            }
        })

        return tagMap
    }

    const tagRank = (tagId: string) => {
        if (positiveTagIds.includes(tagId)) {
            return 0
        }

        if (negativeTagIds.includes(tagId)) {
            return 1
        }

        return 2
    }

    const orderedTags = () =>
        [...createOptionMap().values()].sort((left, right) => {
            const byRank = tagRank(left.id) - tagRank(right.id)
            return byRank === 0
                ? left.label.localeCompare(right.label)
                : byRank
        })

    const activeTags = () =>
        [...positiveTagIds, ...negativeTagIds]
            .map((tagId) => createOptionMap().get(tagId))
            .filter((tag): tag is QueueTagOption => Boolean(tag))

    const emitUpdate = (
        positiveTags: string[],
        negativeTags: string[],
        labels: Record<string, string>,
    ) => {
        const activeTagIds = new Set([...positiveTags, ...negativeTags])
        onupdate({
            negativeTagIds: negativeTags,
            positiveTagIds: positiveTags,
            tagLabels: Object.fromEntries(
                Object.entries(labels).filter(
                    ([tagId, label]) => activeTagIds.has(tagId) && label.trim(),
                ),
            ),
        })
    }

    const togglePositiveTag = (tag: QueueTagOption) => {
        if (disabled) {
            return
        }

        const labels = rememberLabel(tagLabels, tag)
        const positiveTags = positiveTagIds.includes(tag.id)
            ? positiveTagIds.filter((tagId) => tagId !== tag.id)
            : [...positiveTagIds, tag.id]
        const negativeTags = negativeTagIds.filter((tagId) => tagId !== tag.id)
        emitUpdate(positiveTags, negativeTags, labels)
    }

    const toggleNegativeTag = (tag: QueueTagOption) => {
        if (disabled) {
            return
        }

        const labels = rememberLabel(tagLabels, tag)
        const negativeTags = negativeTagIds.includes(tag.id)
            ? negativeTagIds.filter((tagId) => tagId !== tag.id)
            : [...negativeTagIds, tag.id]
        const positiveTags = positiveTagIds.filter((tagId) => tagId !== tag.id)
        emitUpdate(positiveTags, negativeTags, labels)
    }

    const removeTag = (tag: QueueTagOption) => {
        if (disabled) {
            return
        }

        emitUpdate(
            positiveTagIds.filter((tagId) => tagId !== tag.id),
            negativeTagIds.filter((tagId) => tagId !== tag.id),
            tagLabels,
        )
    }

    const clearTags = () => {
        if (disabled) {
            return
        }

        emitUpdate([], [], {})
    }
</script>

<section class="flex flex-col gap-2 rounded-md border p-3">
    <div class="flex flex-wrap items-center justify-between gap-2">
        <div class="text-xs font-medium text-muted-foreground">
            Tags
            {#if hasActiveTags()}
                <span class="ml-1 font-normal">
                    {positiveTagIds.length + negativeTagIds.length} active
                </span>
            {/if}
        </div>
        <div class="flex items-center gap-2">
            {#if onrefresh}
                <Button
                    variant="outline"
                    size="sm"
                    class="h-6 px-2"
                    disabled={disabled || loading}
                    onclick={onrefresh}
                >
                    {#if loading}
                        <LoaderCircle class="animate-spin" />
                    {:else}
                        <RotateCcw />
                    {/if}
                    Refresh
                </Button>
            {/if}
            {#if hasActiveTags()}
                <Button
                    variant="outline"
                    size="sm"
                    class="h-6 px-2"
                    {disabled}
                    onclick={clearTags}
                >
                    Clear
                </Button>
            {/if}
            <Button
                variant="outline"
                size="icon"
                class="size-7"
                title={expanded ? "Collapse tags" : "Expand tags"}
                aria-label={expanded ? "Collapse tags" : "Expand tags"}
                onclick={() => {
                    expanded = !expanded
                }}
            >
                <ChevronDown
                    class={cn("transition-transform", expanded ? "rotate-180" : "")}
                />
            </Button>
        </div>
    </div>

    {#if activeTags().length > 0}
        <div class="flex flex-wrap gap-1">
            {#each activeTags() as tag (tag.id)}
                {@const negativeActive = negativeTagIds.includes(tag.id)}
                <Button
                    variant={negativeActive ? "outline" : "secondary"}
                    size="sm"
                    class={cn(
                        "h-6 gap-1 px-2",
                        negativeActive &&
                            "border-warn/40 bg-warn/10 text-warn hover:bg-warn/20 hover:text-warn",
                    )}
                    {disabled}
                    onclick={() => removeTag(tag)}
                >
                    {negativeActive ? `-${tag.label}` : tag.label}
                    <X class="size-3" />
                </Button>
            {/each}
        </div>
    {/if}

    {#if loadError}
        <p class="text-xs text-warn">{loadError}</p>
    {/if}

    {#if expanded}
        <div class="flex max-h-48 flex-col gap-1 overflow-y-auto pr-1">
            {#each orderedTags() as tag (tag.id)}
                {@const positiveActive = positiveTagIds.includes(tag.id)}
                {@const negativeActive = negativeTagIds.includes(tag.id)}
                <div class="flex items-center gap-1">
                    <Button
                        variant={positiveActive ? "default" : "outline"}
                        size="sm"
                        class={cn(
                            "h-7 min-w-0 flex-1 justify-between px-2",
                            negativeActive &&
                                "border-warn/40 bg-warn/10 text-warn hover:bg-warn/20 hover:text-warn",
                        )}
                        {disabled}
                        onclick={() => togglePositiveTag(tag)}
                    >
                        <span class="truncate">
                            {negativeActive ? `-${tag.label}` : tag.label}
                        </span>
                        {#if typeof tag.count === "number"}
                            <span class="shrink-0 text-[11px] opacity-70">
                                {tag.count}
                            </span>
                        {/if}
                    </Button>
                    <Button
                        variant={negativeActive ? "outline" : "ghost"}
                        size="icon"
                        class={cn(
                            "size-7 rounded-md",
                            negativeActive &&
                                "border-warn/40 bg-warn/10 text-warn hover:bg-warn/20 hover:text-warn",
                        )}
                        title={`Exclude ${tag.label}`}
                        aria-label={`Exclude ${tag.label}`}
                        {disabled}
                        onclick={() => toggleNegativeTag(tag)}
                    >
                        <Minus />
                    </Button>
                </div>
            {/each}
        </div>
    {/if}
</section>
