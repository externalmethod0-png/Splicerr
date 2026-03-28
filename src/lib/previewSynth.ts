import type { PreviewCue } from '../domain/types'

export interface SynthNote {
  at: number
  frequency: number
  gain: number
  length: number
}

export interface SynthSequence {
  filterFrequency: number
  masterGain: number
  notes: SynthNote[]
  oscillatorType: OscillatorType
  releaseSeconds: number
  rootFrequency: number
}

const noteOffsets: Record<string, number> = {
  A: 0,
  'A#': 1,
  B: 2,
  C: 3,
  'C#': 4,
  D: 5,
  'D#': 6,
  E: 7,
  F: 8,
  'F#': 9,
  G: 10,
  'G#': 11,
}

function midiToFrequency(midiNote: number) {
  return 440 * 2 ** ((midiNote - 69) / 12)
}

function getRootMidi(keySignature: string) {
  const [rawRoot = 'A'] = keySignature.trim().split(/\s+/)
  const root =
    rawRoot.length > 1
      ? `${rawRoot[0].toUpperCase()}${rawRoot.slice(1).toLowerCase()}`
      : rawRoot.toUpperCase()

  if (root.length === 2 && root[1] === 'b') {
    const flatMap: Record<string, string> = {
      Ab: 'G#',
      Bb: 'A#',
      Db: 'C#',
      Eb: 'D#',
      Gb: 'F#',
    }

    return 57 + (noteOffsets[flatMap[root] ?? 'A'] ?? 0)
  }

  return 57 + (noteOffsets[root] ?? 0)
}

export function buildSynthSequence(cue: PreviewCue): SynthSequence {
  const isMinor = cue.keySignature.toLowerCase().includes('minor')
  const scale = isMinor ? [0, 3, 5, 7, 10, 12] : [0, 2, 4, 7, 9, 12]
  const typeByTexture: Record<PreviewCue['texture'], OscillatorType> = {
    Glass: 'sine',
    Punch: 'sawtooth',
    Dust: 'square',
    Glide: 'triangle',
  }

  const energyProfile = {
    low: { gain: 0.08, release: 0.34, octave: 0, density: 6 },
    medium: { gain: 0.11, release: 0.28, octave: 12, density: 8 },
    high: { gain: 0.14, release: 0.22, octave: 12, density: 10 },
  }[cue.energy]

  const beatSeconds = 60 / cue.bpm
  const rootMidi = getRootMidi(cue.keySignature)
  const notes = Array.from({ length: energyProfile.density }, (_, index) => {
    const scaleIndex = (cue.seed + index * 2) % scale.length
    const octaveOffset = index % 3 === 0 ? 12 : 0
    const midiNote =
      rootMidi + scale[scaleIndex] + energyProfile.octave + octaveOffset
    const pulse = index % 2 === 0 ? 0.68 : 0.5

    return {
      at: index * beatSeconds * 0.5,
      frequency: midiToFrequency(midiNote),
      gain: energyProfile.gain * (pulse + 0.18),
      length: beatSeconds * pulse,
    }
  })

  return {
    filterFrequency: cue.energy === 'high' ? 2200 : 1600,
    masterGain: energyProfile.gain,
    notes,
    oscillatorType: typeByTexture[cue.texture],
    releaseSeconds: energyProfile.release,
    rootFrequency: midiToFrequency(rootMidi + 12),
  }
}
