import {
  hasNativeBridgeTransport,
  isBridgeUnavailableError,
} from './reaperBridgeAvailability'

const projectCoversStorageKey = 'reagit.project-covers.v1'
const reaperBridgeWaitTimeoutMs = 2000
const projectCoverSize = 128

export interface ProjectAutoCoverResult {
  coverDataUrl: string
  query: string
  sourceDomain: string
  sourcePageUrl: string
}

function canUseLocalStorage() {
  try {
    return typeof window.localStorage !== 'undefined'
  } catch {
    return false
  }
}

function getReaperApi() {
  return window.ReaperAPI as Partial<NonNullable<Window['ReaperAPI']>> | undefined
}

function isStringMap(value: unknown): value is Record<string, string> {
  if (!value || typeof value !== 'object' || Array.isArray(value)) {
    return false
  }

  return Object.values(value).every((entry) => typeof entry === 'string')
}

function isProjectAutoCoverResult(value: unknown): value is ProjectAutoCoverResult {
  if (!value || typeof value !== 'object' || Array.isArray(value)) {
    return false
  }

  const candidate = value as Record<string, unknown>
  return (
    typeof candidate.coverDataUrl === 'string' &&
    typeof candidate.query === 'string' &&
    typeof candidate.sourceDomain === 'string' &&
    typeof candidate.sourcePageUrl === 'string'
  )
}

function sanitizeProjectCovers(projectCovers: Record<string, string>) {
  const nextProjectCovers: Record<string, string> = {}

  for (const [projectId, coverDataUrl] of Object.entries(projectCovers)) {
    if (!projectId || typeof coverDataUrl !== 'string') {
      continue
    }

    const trimmedCoverDataUrl = coverDataUrl.trim()

    if (!trimmedCoverDataUrl.startsWith('data:image/')) {
      continue
    }

    nextProjectCovers[projectId] = trimmedCoverDataUrl
  }

  return nextProjectCovers
}

function readProjectCoversFromLocalStorage() {
  if (!canUseLocalStorage()) {
    return {}
  }

  try {
    const rawValue = window.localStorage.getItem(projectCoversStorageKey)

    if (!rawValue) {
      return {}
    }

    const parsedValue = JSON.parse(rawValue) as unknown

    if (!isStringMap(parsedValue)) {
      return {}
    }

    return sanitizeProjectCovers(parsedValue)
  } catch {
    return {}
  }
}

function writeProjectCoversToLocalStorage(projectCovers: Record<string, string>) {
  if (!canUseLocalStorage()) {
    return
  }

  try {
    window.localStorage.setItem(
      projectCoversStorageKey,
      JSON.stringify(projectCovers),
    )
  } catch {
    // Browser preview persistence is best-effort only.
  }
}

async function waitForProjectCoverBridge() {
  const api = getReaperApi()

  if (api?.GetProjectCovers && api?.SetProjectCover) {
    return true
  }

  return await new Promise<boolean>((resolve) => {
    let finished = false

    function finish() {
      if (finished) {
        return
      }

      finished = true
      document.removeEventListener('reaperapi-ready', finish)
      document.removeEventListener('reaperapi-unavailable', finish)
      window.clearTimeout(timeoutId)
      const nextApi = getReaperApi()
      resolve(Boolean(nextApi?.GetProjectCovers && nextApi?.SetProjectCover))
    }

    const timeoutId = window.setTimeout(finish, reaperBridgeWaitTimeoutMs)
    document.addEventListener('reaperapi-ready', finish)
    document.addEventListener('reaperapi-unavailable', finish)
  })
}

function createImageBitmapFromFile(file: File) {
  return new Promise<HTMLImageElement>((resolve, reject) => {
    const imageUrl = URL.createObjectURL(file)
    const image = new Image()

    image.onload = () => {
      URL.revokeObjectURL(imageUrl)
      resolve(image)
    }

    image.onerror = () => {
      URL.revokeObjectURL(imageUrl)
      reject(new Error('Failed to load the selected image file.'))
    }

    image.src = imageUrl
  })
}

export async function readPersistedProjectCovers(projectIds: string[]) {
  const localProjectCovers = readProjectCoversFromLocalStorage()

  if (await waitForProjectCoverBridge()) {
    const api = getReaperApi()

    if (!api?.GetProjectCovers) {
      throw new Error('Project-cover bridge became unavailable.')
    }

    try {
      const projectCovers = await api.GetProjectCovers(projectIds)
      const sanitizedProjectCovers = sanitizeProjectCovers(
        isStringMap(projectCovers) ? projectCovers : {},
      )

      writeProjectCoversToLocalStorage({
        ...localProjectCovers,
        ...sanitizedProjectCovers,
      })

      return sanitizedProjectCovers
    } catch (error) {
      if (!isBridgeUnavailableError(error)) {
        throw error
      }
    }
  }

  const nextProjectCovers: Record<string, string> = {}

  for (const projectId of projectIds) {
    const coverDataUrl = localProjectCovers[projectId]

    if (coverDataUrl) {
      nextProjectCovers[projectId] = coverDataUrl
    }
  }

  if (hasNativeBridgeTransport()) {
    return {}
  }

  return nextProjectCovers
}

export async function writePersistedProjectCover(
  projectId: string,
  coverDataUrl: string,
) {
  const nextProjectId = projectId.trim()
  const nextCoverDataUrl = coverDataUrl.trim()
  const localProjectCovers = readProjectCoversFromLocalStorage()

  if (!nextProjectId) {
    throw new Error('Project id is required to persist cover art.')
  }

  if (nextCoverDataUrl && !nextCoverDataUrl.startsWith('data:image/')) {
    throw new Error('Project cover must be a data:image URL.')
  }

  if (await waitForProjectCoverBridge()) {
    const api = getReaperApi()

    if (!api?.SetProjectCover) {
      throw new Error('Project-cover bridge became unavailable.')
    }

    try {
      const persistedCoverDataUrl = await api.SetProjectCover(nextProjectId, nextCoverDataUrl)
      const sanitizedPersistedCoverDataUrl =
        typeof persistedCoverDataUrl === 'string' ? persistedCoverDataUrl.trim() : ''

      if (sanitizedPersistedCoverDataUrl && !sanitizedPersistedCoverDataUrl.startsWith('data:image/')) {
        throw new Error('REAPER returned an invalid persisted project cover.')
      }

      const nextProjectCovers = {
        ...localProjectCovers,
      }

      if (sanitizedPersistedCoverDataUrl) {
        nextProjectCovers[nextProjectId] = sanitizedPersistedCoverDataUrl
      } else {
        delete nextProjectCovers[nextProjectId]
      }

      writeProjectCoversToLocalStorage(nextProjectCovers)
      return sanitizedPersistedCoverDataUrl
    } catch (error) {
      if (!isBridgeUnavailableError(error)) {
        throw error
      }
    }
  }

  if (hasNativeBridgeTransport()) {
    throw new Error('Project-cover bridge is unavailable in the embedded runtime.')
  }

  const nextProjectCovers = {
    ...localProjectCovers,
  }

  if (nextCoverDataUrl) {
    nextProjectCovers[nextProjectId] = nextCoverDataUrl
  } else {
    delete nextProjectCovers[nextProjectId]
  }

  writeProjectCoversToLocalStorage(nextProjectCovers)
  return nextCoverDataUrl
}

export async function autoAssignProjectCover(
  projectId: string,
  query: string,
  reroll = false,
) {
  const nextProjectId = projectId.trim()
  const nextQuery = query.trim()
  const localProjectCovers = readProjectCoversFromLocalStorage()

  if (!nextProjectId) {
    throw new Error('Project id is required to auto-assign cover art.')
  }

  if (!nextQuery) {
    throw new Error('A search query is required to auto-assign cover art.')
  }

  if (!(await waitForProjectCoverBridge())) {
    throw new Error('Project-cover bridge is unavailable for automatic cover assignment.')
  }

  const api = getReaperApi()
  if (!api?.AutoAssignProjectCover) {
    throw new Error('Automatic project-cover bridge became unavailable.')
  }

  const result = await api.AutoAssignProjectCover(nextProjectId, nextQuery, reroll)
  if (!isProjectAutoCoverResult(result)) {
    throw new Error('REAPER returned an invalid automatic cover payload.')
  }

  const sanitizedCoverDataUrl = result.coverDataUrl.trim()
  if (!sanitizedCoverDataUrl.startsWith('data:image/')) {
    throw new Error('REAPER returned an invalid automatic project cover.')
  }

  writeProjectCoversToLocalStorage({
    ...localProjectCovers,
    [nextProjectId]: sanitizedCoverDataUrl,
  })

  return {
    ...result,
    coverDataUrl: sanitizedCoverDataUrl,
  }
}

export async function readImageFileAsProjectCover(file: File) {
  const image = await createImageBitmapFromFile(file)
  const canvas = document.createElement('canvas')
  const context = canvas.getContext('2d')

  if (!context) {
    throw new Error('Canvas 2D context is unavailable for cover processing.')
  }

  const cropSize = Math.min(image.naturalWidth, image.naturalHeight)
  const cropOffsetX = Math.round((image.naturalWidth - cropSize) / 2)
  const cropOffsetY = Math.round((image.naturalHeight - cropSize) / 2)

  canvas.width = projectCoverSize
  canvas.height = projectCoverSize
  context.drawImage(
    image,
    cropOffsetX,
    cropOffsetY,
    cropSize,
    cropSize,
    0,
    0,
    projectCoverSize,
    projectCoverSize,
  )

  return canvas.toDataURL('image/png')
}
