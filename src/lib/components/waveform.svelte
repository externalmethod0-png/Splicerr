<script lang="ts">
    import { loading } from "$lib/shared/loading.svelte"
    import { uid } from "$lib/shared/uid"
    import { inview } from "svelte-inview"
    import { cn } from "$lib/utils"
    import { loadWaveformData } from "$lib/shared/waveform-loader"

    const key = `progress-gradient-${uid()}`

    let ref = null! as HTMLButtonElement

    let {
        src,
        progress = 0,
        class: className,
        onseek,
    }: {
        src: string
        progress?: number
        class?: string
        onseek: (progress: number) => void
    } = $props()

    let waveform = $state<number[] | null>(null)

    let loadedSrc = $state("")

    let isLoading = $state(false)

    let isInView = $state(false)

    let activeRequestId = 0

    const loaded = $derived(loadedSrc == src && waveform != null)

    $effect(() => {
        if (isInView && src && !isLoading && !loaded && !loading.fetchError) {
            void fetchWaveform()
        }
    })

    async function fetchWaveform() {
        isLoading = true
        loading.waveformsCount += 1
        const loadingSrc = src
        const requestId = ++activeRequestId

        try {
            const nextWaveform = await loadWaveformData(loadingSrc)

            if (requestId != activeRequestId || loadingSrc != src) {
                console.info("Ignored stale waveform")
                return
            }

            waveform = nextWaveform
            loadedSrc = loadingSrc
        } catch (error) {
            if (requestId != activeRequestId) {
                return
            }

            console.error("Failed loading waveform", error)
        } finally {
            loading.waveformsCount = Math.max(0, loading.waveformsCount - 1)
            if (requestId == activeRequestId) {
                isLoading = false
            }
        }
    }

    function generateWaveformPath(data: number[]) {
        const pathData = []
        const width = 1000
        const height = 200
        const midHeight = height / 2
        const step = width / data.length

        pathData.push(`M 0 ${midHeight}`)
        data.forEach((value, index) => {
            const x = index * step
            const y = midHeight - value * midHeight
            pathData.push(`L ${x} ${y}`)
        })

        for (let i = data.length - 1; i >= 0; i--) {
            const x = i * step
            const y = midHeight + data[i] * midHeight
            pathData.push(`L ${x} ${y}`)
        }

        pathData.push("Z")
        return pathData.join(" ")
    }
</script>

<button
    class={cn(className, "focus:outline-none cursor-grab")}
    use:inview
    tabindex={-1}
    oninview_change={(event) => (isInView = event.detail.inView)}
    onclick={(event) => {
        const rect = ref.getBoundingClientRect()
        progress = (event.clientX - rect.left) / rect.width
        onseek(progress)
    }}
    bind:this={ref}
    aria-label="Waveform"
>
    {#if waveform}
        <svg
            class={cn(
                "size-full transition-transform duration-1000",
                isInView && "",
                !loaded && "scale-y-0"
            )}
            viewBox={`0 0 1000 200`}
            preserveAspectRatio="none"
        >
            <defs>
                <linearGradient id={key} x1="0" y1="0" x2="1" y2="0">
                    <stop
                        offset={`${progress * 100 || 0}%`}
                        stop-color="hsl(var(--primary))"
                    />
                    <stop
                        offset={`${progress * 100 || 0}%`}
                        stop-color="hsl(var(--muted-foreground))"
                    />
                </linearGradient>
            </defs>
            <path d={generateWaveformPath(waveform)} fill={`url(#${key})`} />
        </svg>
    {/if}
</button>
