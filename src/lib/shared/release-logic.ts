export const DESC_ONLY_SORTS = [
    "random",
    "popularity",
    "relevance",
    "recency",
] as const

export type BpmPresentationState = {
    inputRange: [number, number]
    inputText: string
}

export function shouldForceDescendingOrder(sort: string) {
    return DESC_ONLY_SORTS.includes(
        sort as (typeof DESC_ONLY_SORTS)[number]
    )
}

export function resolveAssetFetchPlan(
    currentQueryIdentity: string,
    nextQueryIdentity: string,
    currentPage: number
) {
    const isNewQuery = currentQueryIdentity !== nextQueryIdentity

    return {
        isNewQuery,
        requestedPage: isNewQuery ? 1 : currentPage,
        storedPage: isNewQuery ? 1 : currentPage,
    }
}

export function dedupeItemsByUuid<T extends { uuid: string }>(items: T[]) {
    const uniqueItems: T[] = []
    const seenItemIds = new Set<string>()

    for (const item of items) {
        if (seenItemIds.has(item.uuid)) {
            continue
        }

        seenItemIds.add(item.uuid)
        uniqueItems.push(item)
    }

    return uniqueItems
}

export function appendUniqueItemsByUuid<T extends { uuid: string }>(
    existingItems: T[],
    nextItems: T[]
) {
    const existingItemIds = new Set(existingItems.map((item) => item.uuid))

    return nextItems.filter((item) => !existingItemIds.has(item.uuid))
}

export function filterItemsByExcludedTags<
    T extends { tags?: Array<{ uuid?: string | null }> },
>(items: T[], excludedTagIds: string[]) {
    const excludedTagIdSet = new Set(
        excludedTagIds.map((tagId) => tagId.trim()).filter(Boolean),
    )

    if (excludedTagIdSet.size === 0) {
        return items
    }

    return items.filter(
        (item) =>
            !item.tags?.some((tag) =>
                excludedTagIdSet.has(tag.uuid?.trim() ?? ""),
            ),
    )
}

export function clampBpmValue(
    nextBpm: number,
    minBpm: number,
    maxBpm: number
) {
    return Math.max(minBpm, Math.min(maxBpm, nextBpm))
}

export function createSingleBpmState(
    nextBpm: number,
    minBpm: number,
    maxBpm: number
): BpmPresentationState {
    const clampedBpm = clampBpmValue(nextBpm, minBpm, maxBpm)

    return {
        inputRange: [clampedBpm, clampedBpm],
        inputText: clampedBpm.toString(),
    }
}

export function getBpmPresentationState({
    bpm,
    defaultRange,
    maxBpm,
    minBpm,
    open,
}: {
    bpm: string | null
    defaultRange: [number, number]
    maxBpm: number | null
    minBpm: number | null
    open: boolean
}): BpmPresentationState | null {
    if (bpm) {
        const parsedBpm = parseInt(bpm)

        if (!Number.isNaN(parsedBpm)) {
            return {
                inputRange: [parsedBpm, parsedBpm],
                inputText: bpm,
            }
        }
    }

    if (minBpm != null && maxBpm != null) {
        return {
            inputRange: [minBpm, maxBpm],
            inputText: `${minBpm} - ${maxBpm}`,
        }
    }

    if (!open) {
        return {
            inputRange: defaultRange,
            inputText: "",
        }
    }

    return null
}
