function post(name, value) {
  if (window.webkit && window.webkit.messageHandlers[name])
    window.webkit.messageHandlers[name].postMessage(String(value));
}
function setVal(id, text) {
  document.getElementById(id + '-val').textContent = text;
}
function bindSlider(id, format) {
  const el = document.getElementById(id);
  const handle = () => { setVal(id, format(el.value)); post(id, el.value); };
  el.addEventListener('input', handle);
  handle();
}
bindSlider('tintHue', v => v);
bindSlider('tintStrength', v => v + '%');
bindSlider('reticleSize', v => v);
bindSlider('orbitSpeed', v => (v / 100).toFixed(2));

const mirror = document.getElementById('mirror');
const sendMirror = () => post('mirror', mirror.checked ? 1 : 0);
mirror.addEventListener('change', sendMirror);
sendMirror();
