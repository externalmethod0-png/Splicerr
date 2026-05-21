<script lang="ts">
    import { cn } from "$lib/utils"
    import Button from "$lib/components/ui/button/button.svelte"
    import type { MouseEventHandler } from "svelte/elements"
    import * as Tooltip from "$lib/components/ui/tooltip"

    let {
        class: className,
        active = false,
        label,
        tone = "default",
        variant = "default",
        count,
        onclick,
    }: {
        class?: string
        active?: boolean
        label: string
        tone?: "default" | "negative"
        variant?: "default" | "ghost"
        count: number
        onclick: MouseEventHandler<HTMLButtonElement> &
            MouseEventHandler<HTMLAnchorElement>
    } = $props()
</script>

<Tooltip.Provider>
    <Tooltip.Root>
        <Tooltip.Trigger class="focus:outline-none" tabindex={-1}>
            <Button
                class={cn(
                    "px-2 min-w-14 h-6 justify-center shrink-0",
                    !active && "text-muted-foreground",
                    tone == "negative" &&
                        "border-warn/40 bg-warn/10 text-warn hover:bg-warn/20 hover:text-warn",
                    variant == "ghost" &&
                        tone != "negative" &&
                        "text-muted-foreground hover:bg-secondary/80 border-transparent hover:text-accent-foreground",
                    className
                )}
                variant={tone == "negative"
                    ? "outline"
                    : active
                      ? "default"
                    : variant == "default"
                      ? "outline"
                      : "ghost"}
                {onclick}
                >{label}
            </Button>
        </Tooltip.Trigger>
        <Tooltip.Content>
            <p>{count} Samples</p>
        </Tooltip.Content>
    </Tooltip.Root>
</Tooltip.Provider>
