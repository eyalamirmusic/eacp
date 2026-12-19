// Drives requestAnimationFrame from a ~60 Hz timer, which keeps firing while
// the view is off-screen.
(function () {
  var frameMs = 16;
  window.requestAnimationFrame = function (cb) {
    return setTimeout(function () { cb(performance.now()); }, frameMs);
  };
  window.cancelAnimationFrame = function (id) { clearTimeout(id); };
})();
