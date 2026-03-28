import { useCallback, useEffect, useState } from 'react'
import {
  emptyBridgeSnapshot,
  readReaperBridgeSnapshot,
  type ReaperBridgeSnapshot,
  toggleReaperTransport,
} from '../bridge/reaperApi'

export function useReaperBridge() {
  const [bridgeSnapshot, setBridgeSnapshot] =
    useState<ReaperBridgeSnapshot>(emptyBridgeSnapshot)
  const [isRefreshingBridge, setIsRefreshingBridge] = useState(false)

  function getErrorMessage(error: unknown) {
    if (error instanceof Error) {
      return error.message
    }

    return 'Unknown bridge error'
  }

  const refreshBridgeSnapshot = useCallback(async () => {
    setIsRefreshingBridge(true)

    try {
      const nextSnapshot = await readReaperBridgeSnapshot()
      setBridgeSnapshot(nextSnapshot)
    } catch (error) {
      setBridgeSnapshot({
        ...emptyBridgeSnapshot,
        error: getErrorMessage(error),
      })
    } finally {
      setIsRefreshingBridge(false)
    }
  }, [])

  const toggleTransport = useCallback(async () => {
    let ok = false

    try {
      ok = await toggleReaperTransport()
    } catch {
      ok = false
    }

    if (ok) {
      await refreshBridgeSnapshot()
    }

    return ok
  }, [refreshBridgeSnapshot])

  useEffect(() => {
    void refreshBridgeSnapshot()

    function handleReady() {
      void refreshBridgeSnapshot()
    }

    function handleUnavailable() {
      setBridgeSnapshot(emptyBridgeSnapshot)
    }

    document.addEventListener('reaperapi-ready', handleReady)
    document.addEventListener('reaperapi-unavailable', handleUnavailable)

    return () => {
      document.removeEventListener('reaperapi-ready', handleReady)
      document.removeEventListener('reaperapi-unavailable', handleUnavailable)
    }
  }, [refreshBridgeSnapshot])

  return {
    bridgeSnapshot,
    isRefreshingBridge,
    refreshBridgeSnapshot,
    toggleTransport,
  }
}
