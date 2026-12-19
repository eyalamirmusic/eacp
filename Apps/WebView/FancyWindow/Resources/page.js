var n = 0;
document.getElementById('ping').addEventListener('click', function () {
  n += 1;
  document.getElementById('status').textContent =
    'button clicked ' + n + 'x — still clickable, not dragging';
});
