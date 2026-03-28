export interface ReaperPlatformInfo {
  binaryKind: string
  bridgeVersion: string
  browserBackend: string
  localAppsRoot: string
  localAppsRuntime: boolean
  platform: string
  trustedLocalAppBridge: boolean
}

export interface ReaperCapability {
  id: string
  note: string
  scope: string
  state: 'available' | 'planned'
}

export interface ReaperBridgeSnapshot {
  availableCapabilityCount: number
  capabilities: ReaperCapability[]
  error: string | null
  isAvailable: boolean
  platformInfo: ReaperPlatformInfo | null
  projectPath: string | null
  selectedTrackCount: number | null
  transportState: number | null
}

export const emptyBridgeSnapshot: ReaperBridgeSnapshot = {
  availableCapabilityCount: 0,
  capabilities: [],
  error: null,
  isAvailable: false,
  platformInfo: null,
  projectPath: null,
  selectedTrackCount: null,
  transportState: null,
}

function getReaperApi() {
  return window.ReaperAPI
}

function getErrorMessage(error: unknown) {
  if (error instanceof Error) {
    return error.message
  }

  return 'Unknown bridge error'
}

async function safeStructured<T>(action: () => Promise<T | string>, fallback: T) {
  try {
    const value = await action()
    return typeof value === 'string' ? (JSON.parse(value) as T) : value
  } catch {
    return fallback
  }
}

async function safeValue<T>(action: () => Promise<T>, fallback: T) {
  try {
    return await action()
  } catch {
    return fallback
  }
}

export async function readReaperBridgeSnapshot(): Promise<ReaperBridgeSnapshot> {
  const api = getReaperApi()

  if (!api) {
    return emptyBridgeSnapshot
  }

  try {
    const platformInfo = await safeStructured(
      () => api.GetPlatformInfo(),
      null as ReaperPlatformInfo | null,
    )
    const capabilities = await safeStructured(
      () => api.GetCapabilities(),
      [] as ReaperCapability[],
    )
    const projectPath = await safeValue(() => api.GetProjectPath(), null as string | null)
    const selectedTrackCount = await safeValue(
      () => api.GetSelectedTrackCount(),
      null as number | null,
    )
    const transportState = await safeValue(
      () => api.GetTransportState(),
      null as number | null,
    )

    return {
      availableCapabilityCount: capabilities.filter(
        (capability) => capability.state === 'available',
      ).length,
      capabilities,
      error: null,
      isAvailable: Boolean(platformInfo?.trustedLocalAppBridge),
      platformInfo,
      projectPath,
      selectedTrackCount,
      transportState,
    }
  } catch (error) {
    return {
      ...emptyBridgeSnapshot,
      error: getErrorMessage(error),
    }
  }
}

export async function toggleReaperTransport() {
  const api = getReaperApi()

  if (!api) {
    return false
  }

  try {
    await api.Main_OnCommand(40044, 0)
    return true
  } catch {
    return false
  }
}

export async function openProjectInReaper(projectPath: string) {
  const api = getReaperApi()

  if (!api) {
    return false
  }

  return await api.OpenProject(projectPath)
}

export function getTransportLabel(transportState: number | null) {
  if (transportState === null) {
    return 'Unavailable'
  }

  if (transportState & 4) {
    return 'Recording'
  }

  if (transportState & 2) {
    return 'Paused'
  }

  if (transportState & 1) {
    return 'Playing'
  }

  return 'Stopped'
}
