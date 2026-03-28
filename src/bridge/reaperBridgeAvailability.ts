const bridgeUnavailablePatterns = [
  'bridge became unavailable',
  'bridge is unavailable',
  'transport unavailable',
  'timed out waiting for native bridge response',
  'native bridge call failed',
  'native bridge transport unavailable',
  'current page',
]

type BridgeWindow = Window & {
  chrome?: {
    webview?: {
      postMessage?: (message: unknown) => void
    }
  }
  webkit?: {
    messageHandlers?: {
      reasoundsBridge?: {
        postMessage?: (message: unknown) => void
      }
    }
  }
}

export function getBridgeErrorMessage(error: unknown) {
  if (error instanceof Error) {
    return error.message
  }

  return typeof error === 'string' ? error : 'Unknown bridge error'
}

export function isBridgeUnavailableError(error: unknown) {
  const message = getBridgeErrorMessage(error).toLowerCase()
  return bridgeUnavailablePatterns.some((pattern) => message.includes(pattern))
}

function hasWebView2Transport() {
  try {
    const bridgeWindow = window as BridgeWindow
    return Boolean(
      bridgeWindow.chrome &&
      bridgeWindow.chrome.webview &&
      typeof bridgeWindow.chrome.webview.postMessage === 'function',
    )
  } catch {
    return false
  }
}

function hasWebkitBridgeTransport() {
  try {
    const bridgeWindow = window as BridgeWindow
    return Boolean(
      bridgeWindow.webkit &&
      bridgeWindow.webkit.messageHandlers &&
      bridgeWindow.webkit.messageHandlers.reasoundsBridge &&
      typeof bridgeWindow.webkit.messageHandlers.reasoundsBridge.postMessage === 'function',
    )
  } catch {
    return false
  }
}

export function hasNativeBridgeTransport() {
  return hasWebView2Transport() || hasWebkitBridgeTransport()
}

export function isBrowserPreviewRuntime() {
  return !hasNativeBridgeTransport()
}
