declare module "soundtouchjs" {
    export class SoundTouch {
        pitchSemitones: number
        rate: number
        tempo: number
    }

    export class WebAudioBufferSource {
        constructor(buffer: {
            getChannelData: (channelIndex: number) => Float32Array
            numberOfChannels: number
        })
    }

    export class SimpleFilter {
        constructor(
            sourceSound: WebAudioBufferSource,
            pipe: SoundTouch,
            callback?: () => void,
        )

        extract(target: Float32Array, numFrames?: number): number
    }
}
