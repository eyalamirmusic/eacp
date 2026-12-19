// Leaves window.webkit.messageHandlers undefined inside iframes.
if (window !== window.top && window.webkit) {
  try {
    delete Object.getPrototypeOf(window.webkit).messageHandlers;
    Object.defineProperty(window.webkit, 'messageHandlers',
                          {value: undefined, configurable: false});
  } catch (e) {}
}
