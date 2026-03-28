import type { WorkspaceSnapshot } from './domain/types'

interface ReaperApiPlatformInfo {
  binaryKind: string
  bridgeVersion: string
  browserBackend: string
  localAppsRoot: string
  localAppsRuntime: boolean
  platform: string
  trustedLocalAppBridge: boolean
}

interface ReaperApiCapability {
  id: string
  note: string
  scope: string
  state: 'available' | 'planned'
}

interface ReaperApiProjectCoverResult {
  coverDataUrl: string
  query: string
  sourceDomain: string
  sourcePageUrl: string
}

interface ReaperApiRuntime {
  AutoAssignProjectCover(projectId: string, query?: string, reroll?: boolean): Promise<ReaperApiProjectCoverResult>
  GetCapabilities(): Promise<ReaperApiCapability[]>
  GetProjectCovers(projectIds: string[]): Promise<Record<string, string>>
  GetPlatformInfo(): Promise<ReaperApiPlatformInfo>
  GetProjectPath(): Promise<string>
  GetProjectTextDiff(currentProjectPath: string, comparedProjectPath: string): Promise<string>
  GetProjectRoots(): Promise<string[]>
  GetSelectedTrackCount(): Promise<number>
  GetTransportState(): Promise<number>
  GetWorkspaceSnapshot(projectRoots?: string[]): Promise<WorkspaceSnapshot>
  Main_OnCommand(commandId: number, flag?: number): Promise<boolean>
  OpenProject(projectPath: string): Promise<boolean>
  SetProjectCover(projectId: string, coverDataUrl: string): Promise<string>
  SetProjectRating(projectId: string, rating: number): Promise<boolean>
  SetProjectRoots(projectRoots: string[]): Promise<boolean>
}

declare global {
  interface Window {
    ReaperAPI?: ReaperApiRuntime
  }
}

export {}
