import { startTransition, useDeferredValue, useEffect, useMemo, useState } from 'react'
import './reasounds-theme.css'
import './ReaSoundsApp.css'

type CapabilityStatus = 'available' | 'planned'
type BrowserDataMode = 'browser-preview' | 'native-shell' | 'native-search'
type SampleSortMode = 'relevance' | 'bpm-asc' | 'bpm-desc' | 'duration-asc' | 'duration-desc' | 'pack'

interface ReaSoundsCapability {
  detail: string
  id: string
  label: string
  status: CapabilityStatus
}

interface ReaSoundsSample {
  accent: string
  bpm: number
  category: string
  durationMs: number
  id: string
  keySignature: string
  name: string
  origin: 'reference' | 'native'
  packName: string
  tags: string[]
  waveform: number[]
}

interface ReaSoundsSnapshot {
  bridgeMode: string
  capabilities: ReaSoundsCapability[]
  dataMode: BrowserDataMode
  notice: string
  projectMediaDirectory: string
  projectPath: string
  samples: ReaSoundsSample[]
}

interface ReaSoundsApi {
  GetProjectPath?: () => Promise<string>
  GetSoundBrowserSnapshot?: () => Promise<Partial<ReaSoundsSnapshot>>
  InsertSampleIntoProject?: (sampleId: string) => Promise<boolean>
  PreviewSample?: (sampleId: string) => Promise<boolean>
  SaveSampleToProjectMedia?: (sampleId: string) => Promise<string>
  StartSampleDrag?: (sampleId: string) => Promise<boolean>
  StopSamplePreview?: () => Promise<boolean>
}

const fallbackCapabilities: ReaSoundsCapability[] = [
  {
    detail: 'Reads the current REAPER project path and resolves a Media/ReaSounds target folder when the native host is present.',
    id: 'project-context',
    label: 'Project context',
    status: 'available',
  },
  {
    detail: 'Queries Splice metadata with search, tags, BPM and category filters through the native bridge.',
    id: 'splice-search',
    label: 'Splice search',
    status: 'planned',
  },
  {
    detail: 'Descrambles preview assets, decodes them and renders a clean WAV into the project media folder.',
    id: 'wav-render',
    label: 'Preview to WAV',
    status: 'planned',
  },
  {
    detail: 'Streams or triggers preview playback through the embedded host instead of simulating it in the browser shell.',
    id: 'preview-sample',
    label: 'Preview transport',
    status: 'planned',
  },
  {
    detail: 'Starts a native file drag for the rendered asset so it can land in arrange or external targets.',
    id: 'native-drag',
    label: 'Native drag-out',
    status: 'planned',
  },
  {
    detail: 'Inserts the rendered file on the arrange timeline and keeps it inside Media/ReaSounds.',
    id: 'arrange-insert',
    label: 'Arrange insert',
    status: 'planned',
  },
]

function buildWaveform(seed: number) {
  return Array.from({ length: 28 }, (_entry, index) => {
    const phase = (seed * 0.37 + index * 0.81) % (Math.PI * 2)
    const shape = Math.abs(Math.sin(phase) * 0.72 + Math.cos(phase * 0.61) * 0.28)
    return Math.max(18, Math.min(100, Math.round(shape * 100)))
  })
}

function makeSample(
  id: string,
  name: string,
  packName: string,
  category: string,
  bpm: number,
  keySignature: string,
  durationMs: number,
  tags: string[],
  accent: string,
  seed: number,
): ReaSoundsSample {
  return {
    accent,
    bpm,
    category,
    durationMs,
    id,
    keySignature,
    name,
    origin: 'reference',
    packName,
    tags,
    waveform: buildWaveform(seed),
  }
}

const referenceSamples: ReaSoundsSample[] = [
  makeSample('rs-001', 'Afterglow Vox Chop', 'Magnetic Pop Cuts', 'Vocal', 124, 'A min', 1960, ['airy', 'female', 'hook'], '#ef7f39', 3),
  makeSample('rs-002', 'Dustline Kick 02', 'Warehouse Drums', 'One-shot', 128, 'N/A', 420, ['punchy', 'analog', 'drum'], '#d7572b', 6),
  makeSample('rs-003', 'North Harbor Bass Run', 'City Motion', 'Loop', 130, 'F min', 3180, ['bass', 'rolling', 'club'], '#ffb347', 9),
  makeSample('rs-004', 'Signal Bloom Pad', 'Tape Mirage', 'Loop', 96, 'D maj', 4120, ['wide', 'pad', 'cinematic'], '#8bcf7b', 12),
  makeSample('rs-005', 'Chrome Hat Grid', 'Warehouse Drums', 'One-shot', 128, 'N/A', 290, ['hat', 'tight', 'metallic'], '#6bb38d', 15),
  makeSample('rs-006', 'Ghostlane Perc Lift', 'Neon Pressure', 'FX', 138, 'N/A', 1520, ['fx', 'uplifter', 'transition'], '#7ad9c3', 18),
  makeSample('rs-007', 'Marble Piano Loop', 'Glass Rooms', 'Loop', 88, 'C maj', 5340, ['piano', 'soft', 'melodic'], '#f0d083', 21),
  makeSample('rs-008', 'Side Alley Snare', 'Street Engine', 'One-shot', 92, 'N/A', 360, ['snare', 'crisp', 'boom-bap'], '#f26d5b', 24),
  makeSample('rs-009', 'Nova Arp Stab', 'Neon Pressure', 'Loop', 140, 'E min', 2470, ['arp', 'synth', 'bright'], '#a3df8d', 27),
  makeSample('rs-010', 'Lowlight Texture Bed', 'Tape Mirage', 'FX', 72, 'N/A', 6080, ['texture', 'ambient', 'bed'], '#95b7f2', 30),
  makeSample('rs-011', 'Midnight Guitar Fragment', 'Glass Rooms', 'Loop', 102, 'G maj', 2860, ['guitar', 'organic', 'warm'], '#c1a0ff', 33),
  makeSample('rs-012', 'Latch Clap Layer', 'Street Engine', 'One-shot', 100, 'N/A', 380, ['clap', 'layer', 'dry'], '#ff9d5c', 36),
]

function getReaSoundsApi() {
  return (window as Window & { ReaperAPI?: ReaSoundsApi }).ReaperAPI
}

function getErrorMessage(error: unknown) {
  return error instanceof Error ? error.message : 'Unknown bridge error'
}

function formatDuration(durationMs: number) {
  const totalSeconds = Math.max(1, Math.round(durationMs / 1000))
  const minutes = Math.floor(totalSeconds / 60)
  const seconds = totalSeconds % 60
  return `${minutes}:${seconds.toString().padStart(2, '0')}`
}

function hasAvailableCapability(snapshot: ReaSoundsSnapshot, capabilityId: string) {
  return snapshot.capabilities.some(
    (capability) => capability.id === capabilityId && capability.status === 'available',
  )
}

function createFallbackSnapshot(projectPath = ''): ReaSoundsSnapshot {
  const projectMediaDirectory = projectPath
    ? `${projectPath.replace(/[\\/][^\\/]+$/, '')}\\Media\\ReaSounds`
    : ''

  return {
    bridgeMode: projectPath ? 'Embedded ReaSounds host (fallback catalog)' : 'Browser preview shell',
    capabilities: fallbackCapabilities,
    dataMode: projectPath ? 'native-shell' : 'browser-preview',
    notice: projectPath
      ? 'Native host responded with project context. The Splice search/render bridge is still stubbed, so the shell is showing the local reference catalog.'
      : 'Browser preview mode. The UI is live, but search, preview, drag and WAV render still require the embedded REAPER host.',
    projectMediaDirectory,
    projectPath,
    samples: referenceSamples,
  }
}

function mergeSnapshot(nativeSnapshot: Partial<ReaSoundsSnapshot> | null | undefined) {
  const base = createFallbackSnapshot(nativeSnapshot?.projectPath ?? '')
  if (!nativeSnapshot) {
    return base
  }

  const nativeSamples = nativeSnapshot.samples ?? []
  const nativeCapabilities = nativeSnapshot.capabilities ?? []
  const usingReferenceCatalog = nativeSamples.length === 0

  return {
    ...base,
    ...nativeSnapshot,
    capabilities: nativeCapabilities.length > 0 ? nativeCapabilities : base.capabilities,
    notice: usingReferenceCatalog
      ? `${nativeSnapshot.notice ?? base.notice} Showing the local reference catalog until the native search pipeline is connected.`
      : nativeSnapshot.notice ?? base.notice,
    samples: usingReferenceCatalog ? base.samples : nativeSamples,
  } satisfies ReaSoundsSnapshot
}

export default function ReaSoundsApp() {
  const [snapshot, setSnapshot] = useState<ReaSoundsSnapshot>(createFallbackSnapshot())
  const [notice, setNotice] = useState('Bootstrapping ReaSounds browser shell...')
  const [isLoading, setIsLoading] = useState(true)
  const [busyAction, setBusyAction] = useState('')
  const [searchInput, setSearchInput] = useState('')
  const [search, setSearch] = useState('')
  const [selectedCategory, setSelectedCategory] = useState('all')
  const [selectedTags, setSelectedTags] = useState<string[]>([])
  const [sortMode, setSortMode] = useState<SampleSortMode>('relevance')
  const [selectedSampleId, setSelectedSampleId] = useState('')
  const deferredSearch = useDeferredValue(search.trim().toLowerCase())

  async function refreshSnapshot() {
    setIsLoading(true)
    const api = getReaSoundsApi()

    try {
      if (api?.GetSoundBrowserSnapshot) {
        const nextSnapshot = mergeSnapshot(await api.GetSoundBrowserSnapshot())
        setSnapshot(nextSnapshot)
        setNotice(nextSnapshot.notice)
      } else {
        const projectPath = api?.GetProjectPath ? await api.GetProjectPath().catch(() => '') : ''
        const nextSnapshot = createFallbackSnapshot(projectPath)
        setSnapshot(nextSnapshot)
        setNotice(nextSnapshot.notice)
      }
    } catch (error) {
      const nextSnapshot = createFallbackSnapshot()
      setSnapshot(nextSnapshot)
      setNotice(`Native snapshot failed: ${getErrorMessage(error)}. Showing the local reference catalog instead.`)
    } finally {
      setIsLoading(false)
    }
  }

  useEffect(() => {
    void refreshSnapshot()
  }, [])

  const categories = useMemo(() => ['all', ...new Set(snapshot.samples.map((sample) => sample.category))], [snapshot.samples])
  const tags = useMemo(() => [...new Set(snapshot.samples.flatMap((sample) => sample.tags))].sort(), [snapshot.samples])

  const visibleSamples = useMemo(() => {
    const filtered = snapshot.samples.filter((sample) => {
      const matchesSearch =
        deferredSearch.length === 0 ||
        [sample.name, sample.packName, sample.category, sample.keySignature, ...sample.tags]
          .join(' ')
          .toLowerCase()
          .includes(deferredSearch)

      const matchesCategory = selectedCategory === 'all' || sample.category === selectedCategory
      const matchesTags = selectedTags.length === 0 || selectedTags.every((tag) => sample.tags.includes(tag))

      return matchesSearch && matchesCategory && matchesTags
    })

    const sorted = [...filtered]
    sorted.sort((left, right) => {
      switch (sortMode) {
        case 'bpm-asc':
          return left.bpm - right.bpm || left.name.localeCompare(right.name)
        case 'bpm-desc':
          return right.bpm - left.bpm || left.name.localeCompare(right.name)
        case 'duration-asc':
          return left.durationMs - right.durationMs || left.name.localeCompare(right.name)
        case 'duration-desc':
          return right.durationMs - left.durationMs || left.name.localeCompare(right.name)
        case 'pack':
          return left.packName.localeCompare(right.packName) || left.name.localeCompare(right.name)
        case 'relevance':
        default:
          return left.name.localeCompare(right.name)
      }
    })

    return sorted
  }, [deferredSearch, selectedCategory, selectedTags, snapshot.samples, sortMode])

  useEffect(() => {
    if (visibleSamples.length === 0) {
      if (selectedSampleId !== '') {
        setSelectedSampleId('')
      }
      return
    }

    if (!visibleSamples.some((sample) => sample.id === selectedSampleId)) {
      setSelectedSampleId(visibleSamples[0].id)
    }
  }, [selectedSampleId, visibleSamples])

  const selectedSample = visibleSamples.find((sample) => sample.id === selectedSampleId) ?? null
  const canPreview = hasAvailableCapability(snapshot, 'preview-sample')
  const canSaveWav = hasAvailableCapability(snapshot, 'wav-render')
  const canInsert = hasAvailableCapability(snapshot, 'arrange-insert')
  const canDrag = hasAvailableCapability(snapshot, 'native-drag')

  function handleTagToggle(tag: string) {
    startTransition(() => {
      setSelectedTags((currentTags) =>
        currentTags.includes(tag)
          ? currentTags.filter((currentTag) => currentTag !== tag)
          : [...currentTags, tag],
      )
    })
  }

  async function runBridgeAction(
    actionLabel: string,
    action: (() => Promise<boolean | string>) | undefined,
    successMessage: (result: boolean | string) => string,
  ) {
    if (!selectedSample) {
      setNotice(`${actionLabel} is unavailable because no sample is selected.`)
      return
    }

    if (!action) {
      setNotice(`${actionLabel} is not wired in this build yet.`)
      return
    }

    setBusyAction(actionLabel)

    try {
      const result = await action()
      if (result === false || result === '') {
        setNotice(`${actionLabel} did not complete.`)
      } else {
        setNotice(successMessage(result))
      }
    } catch (error) {
      setNotice(`${actionLabel} failed: ${getErrorMessage(error)}`)
    } finally {
      setBusyAction('')
    }
  }

  function handleSearchChange(value: string) {
    setSearchInput(value)
    startTransition(() => {
      setSearch(value)
    })
  }

  const availableCapabilityCount = snapshot.capabilities.filter(
    (capability) => capability.status === 'available',
  ).length

  return (
    <div className="reasounds-shell">
      <header className="hero panel">
        <div className="hero__copy">
          <p className="hero__eyebrow">ReaSounds</p>
          <h1>Splicerr-style sample browser, re-hosted as a native REAPER WebView extension.</h1>
          <p className="hero__summary">
            This build already runs on the local `ReaGit` host architecture. The current slice is the real shell,
            packaging and bridge contract layer; the Splice search, preview decode, WAV render and drag pipeline are
            explicitly marked as planned until the backend lands.
          </p>
        </div>
        <div className="hero__status">
          <div className="hero__stat">
            <span>Bridge mode</span>
            <strong>{snapshot.bridgeMode}</strong>
          </div>
          <div className="hero__stat">
            <span>Capabilities ready</span>
            <strong>{availableCapabilityCount}/{snapshot.capabilities.length}</strong>
          </div>
          <div className="hero__stat">
            <span>Visible results</span>
            <strong>{visibleSamples.length}</strong>
          </div>
        </div>
      </header>

      <section className="context-strip panel">
        <div>
          <span className="context-strip__label">Notice</span>
          <strong>{notice}</strong>
        </div>
        <div>
          <span className="context-strip__label">Project</span>
          <strong>{snapshot.projectPath || 'No active project path yet'}</strong>
        </div>
        <div>
          <span className="context-strip__label">Target media</span>
          <strong>{snapshot.projectMediaDirectory || 'Media/ReaSounds pending project context'}</strong>
        </div>
        <button className="quiet-button" onClick={() => void refreshSnapshot()} disabled={isLoading}>
          {isLoading ? 'Refreshing...' : 'Refresh bridge'}
        </button>
      </section>

      <div className="workspace-grid">
        <aside className="filter-rail panel">
          <div className="filter-block">
            <p className="filter-block__label">Search</p>
            <input
              className="search-input"
              type="text"
              value={searchInput}
              onChange={(event) => handleSearchChange(event.target.value)}
              placeholder="Search samples, packs, tags, keys"
            />
          </div>

          <div className="filter-block">
            <p className="filter-block__label">Category</p>
            <div className="chip-row">
              {categories.map((category) => (
                <button
                  key={category}
                  className={category === selectedCategory ? 'chip chip--active' : 'chip'}
                  onClick={() => setSelectedCategory(category)}
                >
                  {category}
                </button>
              ))}
            </div>
          </div>

          <div className="filter-block">
            <div className="capability-card__topline">
              <p className="filter-block__label">Tags</p>
              {selectedTags.length > 0 ? (
                <button className="text-button" onClick={() => setSelectedTags([])}>
                  Clear
                </button>
              ) : null}
            </div>
            <div className="chip-row">
              {tags.map((tag) => {
                const active = selectedTags.includes(tag)
                return (
                  <button
                    key={tag}
                    className={active ? 'chip chip--active' : 'chip'}
                    onClick={() => handleTagToggle(tag)}
                  >
                    {tag}
                  </button>
                )
              })}
            </div>
          </div>

          <div className="filter-block">
            <p className="filter-block__label">Sort</p>
            <select
              className="search-input"
              value={sortMode}
              onChange={(event) => setSortMode(event.target.value as SampleSortMode)}
            >
              <option value="relevance">Relevance</option>
              <option value="bpm-asc">BPM ascending</option>
              <option value="bpm-desc">BPM descending</option>
              <option value="duration-asc">Duration ascending</option>
              <option value="duration-desc">Duration descending</option>
              <option value="pack">Pack</option>
            </select>
          </div>

          <div className="capability-stack">
            {snapshot.capabilities.map((capability) => (
              <div key={capability.id} className="capability-card">
                <div className="capability-card__topline">
                  <strong>{capability.label}</strong>
                  <span className={capability.status === 'available' ? 'status-pill status-pill--ready' : 'status-pill'}>
                    {capability.status}
                  </span>
                </div>
                <p>{capability.detail}</p>
              </div>
            ))}
          </div>
        </aside>

        <main className="result-column panel">
          <div className="result-column__header">
            <div>
              <p className="result-column__eyebrow">Catalog</p>
              <h2>{visibleSamples.length} samples in the current shell</h2>
            </div>
            <span className="result-column__mode">{snapshot.dataMode}</span>
          </div>

          <div className="sample-list">
            {visibleSamples.length === 0 ? (
              <div className="empty-state">
                <strong>No samples match the current filters.</strong>
                <p>Clear one or more tags, switch the category back to `all`, or reset the search field.</p>
              </div>
            ) : null}

            {visibleSamples.map((sample) => {
              const active = sample.id === selectedSampleId
              return (
                <button
                  key={sample.id}
                  className={active ? 'sample-row sample-row--active' : 'sample-row'}
                  onClick={() => setSelectedSampleId(sample.id)}
                >
                  <div className="sample-row__meta">
                    <div className="sample-row__titleline">
                      <strong>{sample.name}</strong>
                      <span>{sample.packName}</span>
                    </div>
                    <div className="sample-row__facts">
                      <span>{sample.category}</span>
                      <span>{sample.bpm} BPM</span>
                      <span>{sample.keySignature}</span>
                      <span>{formatDuration(sample.durationMs)}</span>
                    </div>
                  </div>
                  <div className="mini-waveform" aria-hidden="true">
                    {sample.waveform.map((barHeight, index) => (
                      <span
                        key={`${sample.id}-${index}`}
                        style={{ height: `${barHeight}%`, backgroundColor: sample.accent }}
                      />
                    ))}
                  </div>
                </button>
              )
            })}
          </div>
        </main>

        <aside className="detail-column panel">
          {selectedSample ? (
            <>
              <div className="detail-column__header">
                <p className="result-column__eyebrow">Selection</p>
                <h2>{selectedSample.name}</h2>
                <p className="detail-column__pack">{selectedSample.packName}</p>
              </div>

              <div className="hero-waveform" aria-hidden="true">
                {selectedSample.waveform.map((barHeight, index) => (
                  <span
                    key={`${selectedSample.id}-detail-${index}`}
                    style={{ height: `${barHeight}%`, backgroundColor: selectedSample.accent }}
                  />
                ))}
              </div>

              <div className="fact-grid">
                <div>
                  <span>Category</span>
                  <strong>{selectedSample.category}</strong>
                </div>
                <div>
                  <span>BPM</span>
                  <strong>{selectedSample.bpm}</strong>
                </div>
                <div>
                  <span>Key</span>
                  <strong>{selectedSample.keySignature}</strong>
                </div>
                <div>
                  <span>Length</span>
                  <strong>{formatDuration(selectedSample.durationMs)}</strong>
                </div>
              </div>

              <div className="tag-rack">
                {selectedSample.tags.map((tag) => (
                  <span key={tag} className="tag-pill">#{tag}</span>
                ))}
              </div>

              <div className="action-stack">
                <button
                  className="action-button"
                  onClick={() =>
                    void runBridgeAction(
                      'Preview sample',
                      canPreview ? () => getReaSoundsApi()?.PreviewSample?.(selectedSample.id) ?? Promise.resolve(false) : undefined,
                      () => `Preview started for ${selectedSample.name}.`,
                    )
                  }
                  disabled={!canPreview || busyAction.length > 0}
                >
                  Preview
                </button>
                <button
                  className="action-button"
                  onClick={() =>
                    void runBridgeAction(
                      'Render WAV',
                      canSaveWav ? () => getReaSoundsApi()?.SaveSampleToProjectMedia?.(selectedSample.id) ?? Promise.resolve('') : undefined,
                      (result) => `Rendered ${selectedSample.name} to ${String(result)}.`,
                    )
                  }
                  disabled={!canSaveWav || busyAction.length > 0}
                >
                  Render WAV
                </button>
                <button
                  className="action-button"
                  onClick={() =>
                    void runBridgeAction(
                      'Insert in arrange',
                      canInsert ? () => getReaSoundsApi()?.InsertSampleIntoProject?.(selectedSample.id) ?? Promise.resolve(false) : undefined,
                      () => `${selectedSample.name} was inserted on the arrange timeline.`,
                    )
                  }
                  disabled={!canInsert || busyAction.length > 0}
                >
                  Insert
                </button>
                <button
                  className="action-button"
                  onClick={() =>
                    void runBridgeAction(
                      'Start drag',
                      canDrag ? () => getReaSoundsApi()?.StartSampleDrag?.(selectedSample.id) ?? Promise.resolve(false) : undefined,
                      () => `Native drag started for ${selectedSample.name}.`,
                    )
                  }
                  disabled={!canDrag || busyAction.length > 0}
                >
                  Drag out
                </button>
              </div>

              <div className="detail-notes">
                <h3>Implementation notes</h3>
                <ul>
                  <li>UI follows the intended Splicerr browsing flow: search, filter, audition, render and drop.</li>
                  <li>The shell is honest about the current status: catalog interaction is live, while transport/render/drag actions remain disabled until the native bridge advertises them as available.</li>
                  <li>The current sample list is a local reference catalog used to validate layout and bridge wiring while the real Splice backend is under construction.</li>
                </ul>
              </div>
            </>
          ) : (
            <div className="empty-state empty-state--detail">
              <strong>Select a sample to inspect its metadata and action path.</strong>
            </div>
          )}
        </aside>
      </div>
    </div>
  )
}
