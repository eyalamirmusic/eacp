var n = 0;
var hue = 210;
document.getElementById('ping').addEventListener('click', function () {
  document.getElementById('count').textContent = ++n;
});
document.getElementById('swatch').addEventListener('click', function () {
  hue = (hue + 47) % 360;
  this.style.background = 'hsl(' + hue + ' 60% 58%)';
});
