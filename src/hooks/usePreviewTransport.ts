import { useEffect, useRef, useState } from 'react'
import { buildSynthSequence } from '../lib/previewSynth'
import type { PreviewCue } from '../domain/types'

interface PreviewTarget {
  projectId: string
  versionId: string
}

interface PreviewTransport {
  activePreview: PreviewTarget | null
  playPreview: (target: PreviewTarget, cue: PreviewCue) => Promise<void>
  stopPreview: () => void
}

interface WindowWithWebkitAudio extends Window {
  webkitAudioContext?: typeof AudioContext
}

export function usePreviewTransport(): PreviewTransport {
  const [activePreview, setActivePreview] = useState<PreviewTarget | null>(null)
  const audioContextRef = useRef<AudioContext | null>(null)
  const audioElementRef = useRef<HTMLAudioElement | null>(null)
  const activeNodesRef = useRef<AudioScheduledSourceNode[]>([])
  const activeGainsRef = useRef<GainNode[]>([])
  const activeAudioEndHandlerRef = useRef<(() => void) | null>(null)
  const activeAudioErrorHandlerRef = useRef<(() => void) | null>(null)
  const timeoutRef = useRef<number | null>(null)

  function isEmbeddedRuntime() {
    return typeof window.ReaperAPI !== 'undefined'
  }

  function isDirectMediaSource(source: string) {
    return /^(https?:|blob:|data:|file:)/i.test(source)
  }

  function toPlayablePreviewUrl(source: string) {
    if (isDirectMediaSource(source)) {
      return source
    }

    const normalizedSource = source.replace(/\\/g, '/')
    if (/^[A-Za-z]:\//.test(normalizedSource)) {
      return encodeURI(`file:///${normalizedSource}`)
    }

    if (normalizedSource.startsWith('//')) {
      return encodeURI(`file:${normalizedSource}`)
    }

    if (normalizedSource.startsWith('/')) {
      return encodeURI(`file://${normalizedSource}`)
    }

    return encodeURI(normalizedSource)
  }

  function clearMediaAudio() {
    const audioElement = audioElementRef.current
    if (!audioElement) {
      return
    }

    if (activeAudioEndHandlerRef.current) {
      audioElement.removeEventListener('ended', activeAudioEndHandlerRef.current)
      activeAudioEndHandlerRef.current = null
    }

    if (activeAudioErrorHandlerRef.current) {
      audioElement.removeEventListener('error', activeAudioErrorHandlerRef.current)
      activeAudioErrorHandlerRef.current = null
    }

    audioElement.pause()
    audioElement.currentTime = 0
    audioElement.removeAttribute('src')
    audioElement.load()
  }

  function clearScheduledAudio(resetState: boolean) {
    for (const gainNode of activeGainsRef.current) {
      gainNode.gain.cancelScheduledValues(0)
      gainNode.gain.setValueAtTime(0.0001, 0)
    }

    for (const source of activeNodesRef.current) {
      try {
        source.stop()
      } catch {
        // Nodes may have already completed. Stop is only best-effort here.
      }
    }

    activeNodesRef.current = []
    activeGainsRef.current = []
    clearMediaAudio()

    if (timeoutRef.current !== null) {
      window.clearTimeout(timeoutRef.current)
      timeoutRef.current = null
    }

    if (resetState) {
      setActivePreview(null)
    }
  }

  function stopPreview() {
    clearScheduledAudio(true)
  }

  async function playCachedPreview(target: PreviewTarget, cue: PreviewCue) {
    clearScheduledAudio(true)

    const audioElement = audioElementRef.current ?? new Audio()
    audioElementRef.current = audioElement
    audioElement.preload = 'auto'
    audioElement.src = toPlayablePreviewUrl(cue.source)
    audioElement.currentTime = 0

    const handleEnded = () => {
      activeAudioEndHandlerRef.current = null
      activeAudioErrorHandlerRef.current = null
      setActivePreview(null)
    }
    const handleError = () => {
      activeAudioEndHandlerRef.current = null
      activeAudioErrorHandlerRef.current = null
      setActivePreview(null)
    }

    activeAudioEndHandlerRef.current = handleEnded
    activeAudioErrorHandlerRef.current = handleError
    audioElement.addEventListener('ended', handleEnded, { once: true })
    audioElement.addEventListener('error', handleError, { once: true })

    await audioElement.play()
    setActivePreview(target)
  }

  async function playPreview(target: PreviewTarget, cue: PreviewCue) {
    const embeddedRuntime = isEmbeddedRuntime()
    const canUseCachedSource = Boolean(cue.source) && (embeddedRuntime || isDirectMediaSource(cue.source))

    if (canUseCachedSource) {
      try {
        await playCachedPreview(target, cue)
        return
      } catch (error) {
        if (embeddedRuntime) {
          throw error
        }
      }
    }

    if (embeddedRuntime) {
      throw new Error(
        'Preview cache is missing or not ready yet. Enable Splicerr preview autorender and save the project.',
      )
    }

    const audioWindow = window as WindowWithWebkitAudio
    const AudioContextConstructor =
      window.AudioContext ?? audioWindow.webkitAudioContext

    if (!AudioContextConstructor) {
      return
    }

    const sequence = buildSynthSequence(cue)

    if (!audioContextRef.current) {
      audioContextRef.current = new AudioContextConstructor()
    }

    const context = audioContextRef.current

    if (context.state === 'suspended') {
      await context.resume()
    }

    clearScheduledAudio(true)

    const startAt = context.currentTime + 0.04
    const master = context.createGain()
    const filter = context.createBiquadFilter()
    const drone = context.createOscillator()
    const droneGain = context.createGain()

    filter.type = 'lowpass'
    filter.frequency.setValueAtTime(sequence.filterFrequency, startAt)
    filter.Q.setValueAtTime(0.8, startAt)

    master.gain.setValueAtTime(0.0001, startAt)
    master.gain.exponentialRampToValueAtTime(sequence.masterGain, startAt + 0.09)
    master.gain.exponentialRampToValueAtTime(
      0.0001,
      startAt + cue.durationSeconds + sequence.releaseSeconds,
    )

    drone.type = 'sine'
    drone.frequency.setValueAtTime(sequence.rootFrequency, startAt)
    droneGain.gain.setValueAtTime(0.0001, startAt)
    droneGain.gain.exponentialRampToValueAtTime(sequence.masterGain * 0.45, startAt + 0.1)
    droneGain.gain.exponentialRampToValueAtTime(
      0.0001,
      startAt + cue.durationSeconds,
    )

    drone.connect(droneGain)
    droneGain.connect(filter)
    filter.connect(master)
    master.connect(context.destination)

    activeNodesRef.current.push(drone)
    activeGainsRef.current.push(master, droneGain)

    for (const note of sequence.notes) {
      const oscillator = context.createOscillator()
      const noteGain = context.createGain()
      const noteStart = startAt + note.at
      const noteEnd = noteStart + note.length

      oscillator.type = sequence.oscillatorType
      oscillator.frequency.setValueAtTime(note.frequency, noteStart)
      oscillator.detune.setValueAtTime((cue.seed % 5) * 2, noteStart)

      noteGain.gain.setValueAtTime(0.0001, noteStart)
      noteGain.gain.exponentialRampToValueAtTime(note.gain, noteStart + 0.02)
      noteGain.gain.exponentialRampToValueAtTime(0.0001, noteEnd)

      oscillator.connect(noteGain)
      noteGain.connect(filter)

      oscillator.start(noteStart)
      oscillator.stop(noteEnd + sequence.releaseSeconds)

      activeNodesRef.current.push(oscillator)
      activeGainsRef.current.push(noteGain)
    }

    drone.start(startAt)
    drone.stop(startAt + cue.durationSeconds + sequence.releaseSeconds)

    timeoutRef.current = window.setTimeout(() => {
      setActivePreview(null)
      timeoutRef.current = null
    }, Math.ceil((cue.durationSeconds + 0.35) * 1000))

    setActivePreview(target)
  }

  useEffect(() => {
    return () => {
      for (const gainNode of activeGainsRef.current) {
        gainNode.gain.cancelScheduledValues(0)
        gainNode.gain.setValueAtTime(0.0001, 0)
      }

      for (const source of activeNodesRef.current) {
        try {
          source.stop()
        } catch {
          // Nodes may have already completed. Stop is only best-effort here.
        }
      }

      activeNodesRef.current = []
      activeGainsRef.current = []

      if (timeoutRef.current !== null) {
        window.clearTimeout(timeoutRef.current)
        timeoutRef.current = null
      }

      const audioElement = audioElementRef.current
      if (audioElement) {
        if (activeAudioEndHandlerRef.current) {
          audioElement.removeEventListener('ended', activeAudioEndHandlerRef.current)
          activeAudioEndHandlerRef.current = null
        }

        if (activeAudioErrorHandlerRef.current) {
          audioElement.removeEventListener('error', activeAudioErrorHandlerRef.current)
          activeAudioErrorHandlerRef.current = null
        }

        audioElement.pause()
        audioElement.currentTime = 0
        audioElement.removeAttribute('src')
        audioElement.load()
      }

      if (audioContextRef.current) {
        void audioContextRef.current.close()
        audioContextRef.current = null
      }
    }
  }, [])

  return {
    activePreview,
    playPreview,
    stopPreview,
  }
}
