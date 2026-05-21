import type { PackAsset, SampleAsset } from "../splice/types"

const INVALID_PATH_CHARACTERS = /[<>:"/\\|?*]/g
const MAX_RENDERED_SAMPLE_FILE_NAME_LENGTH = 160
const WINDOWS_RESERVED_NAME = /^(con|prn|aux|nul|com[1-9]|lpt[1-9])$/i

function extractLeafName(value: string) {
    const parts = value
        .split(/[\\/]+/)
        .map((part) => part.trim())
        .filter(Boolean)

    return parts.at(-1) ?? ""
}

function stripUnsafeEdges(value: string) {
    return value.replace(/^[. ]+|[. ]+$/g, "")
}

function replaceInvalidPathCharacters(value: string) {
    return Array.from(value, (character) => {
        const codePoint = character.codePointAt(0) ?? 0
        if (codePoint < 0x20) {
            return "_"
        }

        return character
    })
        .join("")
        .replace(INVALID_PATH_CHARACTERS, "_")
}

function sanitizePathSegment(value: string, fallback: string) {
    const sanitized = stripUnsafeEdges(
        replaceInvalidPathCharacters(extractLeafName(value))
            .replace(/\s+/g, " ")
            .trim(),
    )

    if (!sanitized) {
        return fallback
    }

    if (WINDOWS_RESERVED_NAME.test(sanitized)) {
        return `${fallback}_${sanitized}`
    }

    return sanitized
}

function sanitizeStableId(value: string, fallback: string) {
    const sanitized = value
        .trim()
        .replace(/[^a-zA-Z0-9_-]+/g, "_")
        .replace(/^_+|_+$/g, "")

    return sanitized || fallback
}

function sanitizeMetadataToken(value: string) {
    return value
        .trim()
        .replace(/\s+/g, "")
        .replace(/[^a-zA-Z0-9#+_-]+/g, "")
}

function sanitizeOptionalSuffix(value: string) {
    return stripUnsafeEdges(
        replaceInvalidPathCharacters(value.trim()).replace(/\s+/g, "_"),
    )
}

type RenderableSamplePathAsset = Pick<
    SampleAsset,
    "asset_category_slug" | "bpm" | "chord_type" | "key" | "name"
> & {
    tags?: Array<Pick<SampleAsset["tags"][number], "label">>
    uuid?: string
}

interface RenderedSampleFileNameOptions {
    bpm?: number | null
    chordType?: string | null
    key?: string | null
    ordinal?: number
    suffix?: string
}

function getSampleDisplayName(sampleAsset: Pick<SampleAsset, "name">) {
    const leafName = extractLeafName(sampleAsset.name)
    const extensionIndex = leafName.lastIndexOf(".")

    if (extensionIndex <= 0) {
        return leafName || sampleAsset.name
    }

    return leafName.slice(0, extensionIndex)
}

export function buildPackDirectoryName(pack: Pick<PackAsset, "name" | "uuid">) {
    const packName = sanitizePathSegment(pack.name, "pack")
    const packId = sanitizeStableId(pack.uuid, "pack")

    return `${packName}__${packId}`
}

function formatOrdinalPrefix(ordinal?: number) {
    const normalizedOrdinal =
        typeof ordinal === "number" && Number.isFinite(ordinal)
            ? Math.max(1, Math.floor(ordinal))
            : 1

    return normalizedOrdinal.toString().padStart(2, "0")
}

function formatCategoryToken(category: SampleAsset["asset_category_slug"]) {
    return category === "loop" ? "Loop" : "Oneshot"
}

function formatKeyToken(
    key: string | null | undefined,
    chordType: string | null | undefined,
) {
    const normalizedKey = sanitizeMetadataToken(key ?? "").toUpperCase()
    if (!normalizedKey) {
        return ""
    }

    const normalizedChordType = chordType?.trim().toLowerCase()
    if (normalizedChordType === "minor" || normalizedChordType === "min") {
        return `${normalizedKey}m`
    }

    return normalizedKey
}

function formatBpmToken(
    category: SampleAsset["asset_category_slug"],
    bpm: number | null | undefined,
) {
    if (category !== "loop" || typeof bpm !== "number" || !Number.isFinite(bpm) || bpm <= 0) {
        return ""
    }

    const roundedBpm = Math.round(bpm * 10) / 10
    const formattedBpm = Number.isInteger(roundedBpm)
        ? roundedBpm.toString()
        : roundedBpm.toFixed(1)

    return `${formattedBpm}BPM`
}

function pushUniqueToken(tokens: string[], seen: Set<string>, value: string) {
    const token = sanitizeMetadataToken(value)
    if (!token) {
        return
    }

    const identity = token.toLowerCase()
    if (seen.has(identity)) {
        return
    }

    seen.add(identity)
    tokens.push(token)
}

function trimFileNameToLimit(fileName: string) {
    if (fileName.length <= MAX_RENDERED_SAMPLE_FILE_NAME_LENGTH) {
        return fileName
    }

    const extension = ".wav"
    const stemLimit = MAX_RENDERED_SAMPLE_FILE_NAME_LENGTH - extension.length
    return `${stripUnsafeEdges(fileName.slice(0, stemLimit))}${extension}`
}

export function buildRenderedSampleFileName(
    sampleAsset: RenderableSamplePathAsset,
    options: RenderedSampleFileNameOptions = {},
) {
    const categoryToken = formatCategoryToken(sampleAsset.asset_category_slug)
    const tokens = [categoryToken]
    const seenTokens = new Set([categoryToken.toLowerCase()])
    for (const tag of sampleAsset.tags ?? []) {
        pushUniqueToken(tokens, seenTokens, tag.label)
    }

    pushUniqueToken(
        tokens,
        seenTokens,
        formatKeyToken(
            options.key ?? sampleAsset.key,
            options.chordType ?? sampleAsset.chord_type,
        ),
    )
    pushUniqueToken(
        tokens,
        seenTokens,
        formatBpmToken(
            sampleAsset.asset_category_slug,
            options.bpm ?? sampleAsset.bpm,
        ),
    )

    const sampleName = sanitizePathSegment(
        getSampleDisplayName(sampleAsset),
        "sample",
    )
    const safeSuffix = sanitizeOptionalSuffix(options.suffix ?? "")
    const prefix = `${formatOrdinalPrefix(options.ordinal)}. `
    const metadataPart = tokens.join("_")
    const displayNamePart = `[${sampleName}]${safeSuffix}`
    const fullFileName = `${prefix}${metadataPart}_${displayNamePart}.wav`

    if (fullFileName.length <= MAX_RENDERED_SAMPLE_FILE_NAME_LENGTH) {
        return fullFileName
    }

    return trimFileNameToLimit(`${prefix}${metadataPart}.wav`)
}

export function buildSampleRelativePath(
    sampleAsset: RenderableSamplePathAsset,
    options: RenderedSampleFileNameOptions = {},
) {
    return buildRenderedSampleFileName(sampleAsset, options)
}

export function buildPackCoverRelativePath(pack: Pick<PackAsset, "name" | "uuid">) {
    return `${buildPackDirectoryName(pack)}/cover.jpg`
}
