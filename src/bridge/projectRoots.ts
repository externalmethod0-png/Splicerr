import {
  hasNativeBridgeTransport,
  isBridgeUnavailableError,
} from './reaperBridgeAvailability'

const projectRootsStorageKey = 'reagit.project-roots.v1'
const reaperBridgeWaitTimeoutMs = 2000

function stripWrappingQuotes(value: string) {
  if (value.length >= 2 && value.startsWith('"') && value.endsWith('"')) {
    return value.slice(1, -1)
  }

  if (value.length >= 2 && value.startsWith('\u201C') && value.endsWith('\u201D')) {
    return value.slice(1, -1)
  }

  return value
}

function stripInvisiblePathCharacters(projectRoot: string) {
  let sanitizedRoot = ''

  for (const character of projectRoot) {
    const codePoint = character.codePointAt(0) ?? 0
    const isAsciiControl = codePoint < 0x20 || codePoint === 0x7f
    const isDirectionalFormatting =
      (codePoint >= 0x200b && codePoint <= 0x200f) ||
      (codePoint >= 0x202a && codePoint <= 0x202e) ||
      codePoint === 0x2060 ||
      (codePoint >= 0x2066 && codePoint <= 0x2069) ||
      codePoint === 0xfeff

    if (isAsciiControl || isDirectionalFormatting) {
      continue
    }

    sanitizedRoot += character
  }

  return sanitizedRoot
}

function sanitizeProjectRootText(projectRoot: string) {
  return stripWrappingQuotes(stripInvisiblePathCharacters(projectRoot).trim()).trim()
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

function isWindowsEnvironment() {
  try {
    const navigatorWithUserAgentData = window.navigator as Navigator & {
      userAgentData?: { platform?: string }
    }
    const platform =
      navigatorWithUserAgentData.userAgentData?.platform ?? window.navigator.platform ?? ''
    return /win/i.test(platform)
  } catch {
    return false
  }
}

function normalizeProjectRoot(projectRoot: string) {
  let unquotedRoot = sanitizeProjectRootText(projectRoot)

  if (!unquotedRoot) {
    return ''
  }

  if (isWindowsEnvironment() && unquotedRoot.includes('"')) {
    unquotedRoot = unquotedRoot.replace(/"/g, '\\')
  }

  const preferredSeparator = isWindowsEnvironment() ? '\\' : '/'
  const hadUncPrefix = /^[\\/]{2}/.test(unquotedRoot)
  let normalizedRoot = unquotedRoot.replace(/[\\/]+/g, preferredSeparator)

  if (hadUncPrefix) {
    const uncPrefix = preferredSeparator + preferredSeparator
    const trimmedNormalizedRoot = normalizedRoot.replace(
      new RegExp(`^\\${preferredSeparator}+`),
      '',
    )
    normalizedRoot = uncPrefix + trimmedNormalizedRoot
  }

  if (preferredSeparator === '\\') {
    normalizedRoot = normalizedRoot.replace(/^([A-Za-z]:)\\+/, '$1\\')
    if (!/^[A-Za-z]:\\$/.test(normalizedRoot) && !/^\\\\[^\\]+\\[^\\]+\\?$/.test(normalizedRoot)) {
      normalizedRoot = normalizedRoot.replace(/\\+$/, '')
    }
  } else {
    normalizedRoot = normalizedRoot.replace(/^([A-Za-z]:)\/+/, '$1/')
    if (normalizedRoot !== '/') {
      normalizedRoot = normalizedRoot.replace(/\/+$/, '')
    }
  }

  return normalizedRoot
}

function isStringArray(value: unknown): value is string[] {
  return Array.isArray(value) && value.every((entry) => typeof entry === 'string')
}

function readProjectRootsFromLocalStorage() {
  if (!canUseLocalStorage()) {
    return []
  }

  try {
    const rawValue = window.localStorage.getItem(projectRootsStorageKey)

    if (!rawValue) {
      return []
    }

    const parsedValue = JSON.parse(rawValue) as unknown

    if (!isStringArray(parsedValue)) {
      return []
    }

    return normalizeProjectRoots(parsedValue)
  } catch {
    return []
  }
}

function writeProjectRootsToLocalStorage(projectRoots: string[]) {
  if (!canUseLocalStorage()) {
    return
  }

  try {
    window.localStorage.setItem(
      projectRootsStorageKey,
      JSON.stringify(projectRoots),
    )
  } catch {
    // Browser preview persistence is best-effort only.
  }
}

async function waitForProjectRootsBridge() {
  const api = getReaperApi()

  if (api?.GetProjectRoots && api?.SetProjectRoots) {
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
      resolve(Boolean(nextApi?.GetProjectRoots && nextApi?.SetProjectRoots))
    }

    const timeoutId = window.setTimeout(finish, reaperBridgeWaitTimeoutMs)
    document.addEventListener('reaperapi-ready', finish)
    document.addEventListener('reaperapi-unavailable', finish)
  })
}

export function normalizeProjectRoots(projectRoots: string[]) {
  const normalizedRoots: string[] = []
  const seenRoots = new Set<string>()

  for (const projectRoot of projectRoots) {
    const trimmedRoot = normalizeProjectRoot(projectRoot)

    if (!trimmedRoot) {
      continue
    }

    const dedupeKey = trimmedRoot.replace(/[\\/]+/g, '\\').toLowerCase()

    if (seenRoots.has(dedupeKey)) {
      continue
    }

    seenRoots.add(dedupeKey)
    normalizedRoots.push(trimmedRoot)
  }

  return normalizedRoots
}

export function getEditableProjectRoots(projectRoots: string[]) {
  return projectRoots.length > 0 ? [...projectRoots] : ['']
}

export async function readPersistedProjectRoots() {
  if (await waitForProjectRootsBridge()) {
    const api = getReaperApi()

    if (!api?.GetProjectRoots) {
      throw new Error('Project-roots bridge became unavailable.')
    }

    try {
      const projectRoots = await api.GetProjectRoots()
      const normalizedRoots = normalizeProjectRoots(
        isStringArray(projectRoots) ? projectRoots : [],
      )

      writeProjectRootsToLocalStorage(normalizedRoots)
      return normalizedRoots
    } catch (error) {
      if (!isBridgeUnavailableError(error)) {
        throw error
      }
    }
  }

  if (hasNativeBridgeTransport()) {
    return []
  }

  return readProjectRootsFromLocalStorage()
}

export async function writePersistedProjectRoots(projectRoots: string[]) {
  const normalizedRoots = normalizeProjectRoots(projectRoots)
  let effectiveRoots = normalizedRoots

  if (await waitForProjectRootsBridge()) {
    const api = getReaperApi()

    if (!api?.SetProjectRoots) {
      throw new Error('Project-roots bridge became unavailable.')
    }

    try {
      const persisted = await api.SetProjectRoots(normalizedRoots)

      if (!persisted) {
        throw new Error('REAPER rejected the project-root update.')
      }

      if (api.GetProjectRoots) {
        const persistedRoots = await api.GetProjectRoots()
        effectiveRoots = normalizeProjectRoots(
          isStringArray(persistedRoots) ? persistedRoots : normalizedRoots,
        )
      }
    } catch (error) {
      if (!isBridgeUnavailableError(error)) {
        throw error
      }
    }
  } else {
    if (hasNativeBridgeTransport()) {
      throw new Error('Project-roots bridge is unavailable in the embedded runtime.')
    }

    writeProjectRootsToLocalStorage(normalizedRoots)
  }

  writeProjectRootsToLocalStorage(effectiveRoots)
  return effectiveRoots
}
