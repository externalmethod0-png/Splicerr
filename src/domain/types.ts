export const projectStages = [
  'Tracking',
  'Needs bounce',
  'Client review',
  'Released',
] as const

export const projectTypes = [
  'Project',
  'Track',
  'Recording',
  'Mix',
  'Mastering',
  'Podcast',
  'Sound Design',
  'Sketch',
] as const

export type ProjectStage = (typeof projectStages)[number]
export type ProjectType = (typeof projectTypes)[number]

export type PreviewStatus = 'Ready' | 'Queued' | 'Missing'
export type VersionStatus = 'Idea' | 'Checkpoint' | 'Review' | 'Release'
export type PreviewTexture = 'Glass' | 'Punch' | 'Dust' | 'Glide'
export type CapabilityStatus = 'ready' | 'in-progress' | 'planned'

export interface PreviewCue {
  bpm: number
  durationSeconds: number
  energy: 'low' | 'medium' | 'high'
  keySignature: string
  seed: number
  source: string
  texture: PreviewTexture
}

export interface VersionDiff {
  addedTracks: number
  removedTracks: number
  fxTouched: number
  markersTouched: number
  summary: string
  tempoShift: number
}

export interface ProjectVersion {
  createdAt: string
  diff: VersionDiff
  id: string
  label: string
  note: string
  path?: string
  preview: PreviewCue
  status: VersionStatus
}

export interface ProjectPalette {
  accent: string
  glow: string
  surface: string
}

export interface ProjectMetrics {
  activeHours: number
  frozenTracks: number
  openHours: number
  plugins: number
  spentHours: number
  stems: number
  tracks: number
}

export interface Project {
  artist: string
  client: string
  id: string
  keySignature: string
  lastOpenedAt: string
  metrics: ProjectMetrics
  nextAction: string
  notes: string[]
  palette: ProjectPalette
  path: string
  previewStatus: PreviewStatus
  projectType: ProjectType
  rating: number
  smartTags: string[]
  stage: ProjectStage
  summary: string
  tags: string[]
  title: string
  versions: ProjectVersion[]
  waveform: number[]
  bpm: number
}

export interface BridgeCapability {
  detail: string
  id: string
  label: string
  status: CapabilityStatus
}

export interface WorkspaceScanStats {
  backupProjectFiles: number
  currentProjectFiles: number
  reachableRoots: number
  scannedRoots: number
  totalProjectFiles: number
}

export interface WorkspaceSnapshot {
  bridgeMode: string
  capabilities: BridgeCapability[]
  projectRoots: string[]
  previewQueueDepth: number
  projects: Project[]
  scanStats: WorkspaceScanStats
  workspaceName: string
}

export interface PreviewRenderJob {
  estimatedSeconds: number
  jobId: string
  projectId: string
  status: 'queued' | 'rendering' | 'ready'
  versionId: string
}
