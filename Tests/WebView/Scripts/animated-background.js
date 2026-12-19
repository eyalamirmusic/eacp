var hue = 0;

function tick() {
  hue = (hue + 7) % 360;
  document.body.style.background = 'hsl(' + hue + ',80%,50%)';
  requestAnimationFrame(tick);
}

requestAnimationFrame(tick);
window.webkit.messageHandlers.ready.postMessage('ready');
