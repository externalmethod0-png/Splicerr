import { SoundTouch, SimpleFilter, WebAudioBufferSource } from "soundtouchjs"

const SOUND_TOUCH_BLOCK_SIZE = 4096

// soundtouchjs only runs its pipe once its input FIFO holds this many frames and
// otherwise bails out of fillOutputBuffer(), so the final partial chunk of a
// source is never processed. Feeding extra frames past the end of the loop makes
// the real tail flush through the stretcher instead of being dropped.
const SOUND_TOUCH_INPUT_BUFFER_FRAMES = 8192 * 2
const FLUSH_PADDING_FRAMES = SOUND_TOUCH_INPUT_BUFFER_FRAMES * 3

export interface LoopFitRenderOptions {
    pitchSemitones: number
    targetFrameCount?: number | null
    tempoRatio: number
}

type BufferLike = {
    getChannelData: (channelIndex: number) => Float32Array
    numberOfChannels: number
}

function buildBufferLike(channels: Float32Array[]): BufferLike {
    return {
        getChannelData(channelIndex: number) {
            return channels[channelIndex] ?? channels[0]
        },
        numberOfChannels: channels.length,
    }
}

/**
 * Extends every channel past the end of the loop so the stretcher can flush the
 * real tail. The padding repeats the loop from its start, which keeps the audio
 * that bleeds into the final processed window musically continuous; it is cut
 * away again once the output reaches its target length.
 */
function buildFlushPaddedChannels(
    channels: Float32Array[],
    paddingFrames: number,
) {
    return channels.map((channel) => {
        const padded = new Float32Array(channel.length + paddingFrames)
        padded.set(channel, 0)

        if (channel.length > 0) {
            for (let offset = 0; offset < paddingFrames; offset += 1) {
                padded[channel.length + offset] = channel[offset % channel.length]
            }
        }

        return padded
    })
}

function concatChannelChunks(chunks: Float32Array[], totalLength: number) {
    const result = new Float32Array(totalLength)
    let offset = 0

    for (const chunk of chunks) {
        if (offset >= totalLength) {
            break
        }

        const writable = Math.min(chunk.length, totalLength - offset)
        result.set(chunk.subarray(0, writable), offset)
        offset += writable
    }

    return result
}

export function resolveNaturalFrameCount(
    sourceFrames: number,
    tempoRatio: number,
) {
    return Math.max(1, Math.round(sourceFrames / tempoRatio))
}

/**
 * Time-stretches (and optionally pitch-shifts) a decoded loop, returning exactly
 * `targetFrameCount` frames per channel so the rendered WAV lands on the project
 * grid instead of drifting by whatever the stretcher happened to emit.
 */
export function renderLoopFitAudio(
    channels: Float32Array[],
    options: LoopFitRenderOptions,
): Float32Array[] {
    const { pitchSemitones, tempoRatio } = options
    const sourceFrames = channels[0]?.length ?? 0

    if (
        channels.length === 0 ||
        sourceFrames === 0 ||
        !Number.isFinite(tempoRatio) ||
        tempoRatio <= 0
    ) {
        return channels
    }

    const targetFrameCount =
        options.targetFrameCount && options.targetFrameCount > 0
            ? Math.round(options.targetFrameCount)
            : resolveNaturalFrameCount(sourceFrames, tempoRatio)

    const isTempoNeutral = Math.abs(tempoRatio - 1) < 0.0001
    const isPitchNeutral = Math.abs(pitchSemitones) < 0.0001

    if (isTempoNeutral && isPitchNeutral) {
        return targetFrameCount === sourceFrames
            ? channels
            : channels.map((channel) =>
                  concatChannelChunks([channel], targetFrameCount),
              )
    }

    const soundTouch = new SoundTouch()
    soundTouch.tempo = tempoRatio
    soundTouch.pitchSemitones = pitchSemitones

    const filter = new SimpleFilter(
        new WebAudioBufferSource(
            buildBufferLike(
                buildFlushPaddedChannels(channels, FLUSH_PADDING_FRAMES),
            ),
        ),
        soundTouch,
    )

    const leftChunks: Float32Array[] = []
    const rightChunks: Float32Array[] = []
    let totalFrames = 0

    while (totalFrames < targetFrameCount) {
        const block = new Float32Array(SOUND_TOUCH_BLOCK_SIZE * 2)
        const extractedFrames = filter.extract(block, SOUND_TOUCH_BLOCK_SIZE)

        if (extractedFrames <= 0) {
            break
        }

        const left = new Float32Array(extractedFrames)
        const right = new Float32Array(extractedFrames)

        for (let frameIndex = 0; frameIndex < extractedFrames; frameIndex += 1) {
            left[frameIndex] = block[frameIndex * 2]
            right[frameIndex] = block[frameIndex * 2 + 1]
        }

        leftChunks.push(left)
        rightChunks.push(right)
        totalFrames += extractedFrames
    }

    if (totalFrames === 0) {
        return channels
    }

    if (channels.length === 1) {
        return [concatChannelChunks(leftChunks, targetFrameCount)]
    }

    return [
        concatChannelChunks(leftChunks, targetFrameCount),
        concatChannelChunks(rightChunks, targetFrameCount),
    ]
}
