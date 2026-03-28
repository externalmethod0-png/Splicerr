import { workspaceSnapshot } from '../data/mockWorkspace'
import {
  hasNativeBridgeTransport,
  isBridgeUnavailableError,
} from '../bridge/reaperBridgeAvailability'
import type { WorkspaceSnapshot } from '../domain/types'

const reaperBridgeWaitTimeoutMs = 2000

function wait(ms: number) {
  return new Promise<void>((resolve) => {
    window.setTimeout(resolve, ms)
  })
}

function getReaperApi() {
  return window.ReaperAPI as Partial<NonNullable<Window['ReaperAPI']>> | undefined
}

async function waitForWorkspaceBridge() {
  const api = getReaperApi()

  if (api?.GetWorkspaceSnapshot) {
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
      resolve(Boolean(getReaperApi()?.GetWorkspaceSnapshot))
    }

    const timeoutId = window.setTimeout(finish, reaperBridgeWaitTimeoutMs)
    document.addEventListener('reaperapi-ready', finish)
    document.addEventListener('reaperapi-unavailable', finish)
  })
}

function cloneMockWorkspace(projectRoots: string[]) {
  const snapshot = structuredClone(workspaceSnapshot)
  snapshot.projectRoots = [...projectRoots]
  snapshot.scanStats.scannedRoots = projectRoots.length
  snapshot.scanStats.reachableRoots = projectRoots.length
  return snapshot
}

function buildUnavailableWorkspaceSnapshot(projectRoots: string[]) {
  const snapshot = structuredClone(workspaceSnapshot)
  snapshot.bridgeMode = 'Embedded Reaper React runtime (bridge unavailable)'
  snapshot.capabilities = []
  snapshot.projectRoots = [...projectRoots]
  snapshot.projects = []
  snapshot.previewQueueDepth = 0
  snapshot.scanStats = {
    backupProjectFiles: 0,
    currentProjectFiles: 0,
    reachableRoots: 0,
    scannedRoots: projectRoots.length,
    totalProjectFiles: 0,
  }
  snapshot.workspaceName = 'Splicerr project library'
  return snapshot
}

export async function loadWorkspaceSnapshot(projectRoots: string[]) {
  const bridgeReady = await waitForWorkspaceBridge()
  const getWorkspaceSnapshot = bridgeReady ? getReaperApi()?.GetWorkspaceSnapshot : undefined

  if (getWorkspaceSnapshot) {
    try {
      return await getWorkspaceSnapshot(projectRoots)
    } catch (error) {
      if (!isBridgeUnavailableError(error)) {
        throw error
      }

      await wait(80)
      return buildUnavailableWorkspaceSnapshot(projectRoots)
    }
  }

  if (hasNativeBridgeTransport()) {
    await wait(80)
    return buildUnavailableWorkspaceSnapshot(projectRoots)
  }

  await wait(180)
  return cloneMockWorkspace(projectRoots)
}

export async function loadProjectTextDiff(
  currentProjectPath: string,
  comparedProjectPath: string,
) {
  const api = getReaperApi()
  const getProjectTextDiff = api?.GetProjectTextDiff

  if (getProjectTextDiff) {
    try {
      return await getProjectTextDiff(currentProjectPath, comparedProjectPath)
    } catch (error) {
      if (!isBridgeUnavailableError(error)) {
        throw error
      }

      return [
        'TEXT DIFF REPORT',
        '',
        `CURRENT : ${currentProjectPath}`,
        `COMPARE : ${comparedProjectPath}`,
        '',
        'Native text diff is temporarily unavailable because the embedded bridge did not respond.',
      ].join('\n')
    }
  }

  if (hasNativeBridgeTransport()) {
    return [
      'TEXT DIFF REPORT',
      '',
      `CURRENT : ${currentProjectPath}`,
      `COMPARE : ${comparedProjectPath}`,
      '',
      'Native text diff is unavailable because the embedded bridge did not initialize.',
    ].join('\n')
  }

  await wait(120)
  return [
    'TEXT DIFF REPORT',
    '',
    `CURRENT : ${currentProjectPath}`,
    `COMPARE : ${comparedProjectPath}`,
    '',
    'Native text diff is unavailable in browser preview mode.',
  ].join('\n')
}

export async function persistProjectRating(projectId: string, rating: number) {
  const api = getReaperApi()
  const normalizedRating = Math.max(0, Math.min(5, Math.round(rating)))
  const setProjectRating = api?.SetProjectRating

  if (setProjectRating) {
    try {
      return await setProjectRating(projectId, normalizedRating)
    } catch (error) {
      if (!isBridgeUnavailableError(error)) {
        throw error
      }

      return false
    }
  }

  if (hasNativeBridgeTransport()) {
    return false
  }

  await wait(80)
  return true
}

export function buildWorkspaceNotice(snapshot: WorkspaceSnapshot) {
  if (snapshot.bridgeMode.toLowerCase().includes('bridge unavailable')) {
      return 'Native bridge is unavailable. Splicerr started without demo data, but workspace scanning is currently offline.'
  }

  const projectCount = snapshot.scanStats.currentProjectFiles
  const backupCount = snapshot.scanStats.backupProjectFiles
  const projectRootCount = snapshot.projectRoots.length
  const reachableRootCount = snapshot.scanStats.reachableRoots

  if (projectRootCount === 0) {
    return 'No project roots saved yet. Add at least one folder above and press Scan.'
  }

  if (reachableRootCount === 0) {
    return `${projectRootCount} project root${projectRootCount === 1 ? '' : 's'} saved. Scanner could not access any root folders yet.`
  }

  if (projectCount === 0) {
    return `${projectRootCount} project root${projectRootCount === 1 ? '' : 's'} saved. Recursive scanner checked ${reachableRootCount} reachable root${reachableRootCount === 1 ? '' : 's'} and found no .rpp project files yet.`
  }

  const backupSuffix =
    backupCount > 0
      ? ` Found ${backupCount} .rpp-bak backup file${backupCount === 1 ? '' : 's'} too.`
      : ''

  return `${projectRootCount} project root${projectRootCount === 1 ? '' : 's'} saved. Recursive scanner found ${projectCount} .rpp project file${projectCount === 1 ? '' : 's'} across ${reachableRootCount} reachable root${reachableRootCount === 1 ? '' : 's'}.${backupSuffix}`
}
