var c = document.getElementById('c');
c.width = 60;
c.height = 40;
var ctx = c.getContext('2d');
window.__frames = 0;

function post(name) {
  window.webkit.messageHandlers[name].postMessage(name);
}

function frame() {
  ctx.fillStyle = '#10c020';
  ctx.fillRect(0, 0, 60, 40);
  if (++window.__frames < 3)
    requestAnimationFrame(frame);
  else
    post('painted');
}

function centrePixel() {
  var d = ctx.getImageData(30, 20, 1, 1).data;
  return d[0] + ',' + d[1] + ',' + d[2] + ',' + d[3];
}

function frameCount() {
  return String(window.__frames);
}

requestAnimationFrame(frame);
setTimeout(function () { post('ready'); }, 50);
