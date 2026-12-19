function appRegionOf(selector) {
  return window.__eacpResolveAppRegion(document.querySelector(selector));
}

function windowButtonOf(selector) {
  return window.__eacpResolveWindowButton(document.querySelector(selector));
}

function platformAttribute() {
  return document.documentElement.getAttribute('data-eacp-platform');
}

function maximizedMark() {
  return document.documentElement.hasAttribute('data-eacp-maximized') ? 'yes' : 'no';
}

function computedPropertyOf(id, property) {
  return getComputedStyle(document.getElementById(id)).getPropertyValue(property).trim();
}

function viewportSize() {
  return innerWidth + 'x' + innerHeight;
}

function viewportWidth() {
  return String(innerWidth);
}

function documentHasFocus() {
  return String(document.hasFocus());
}

function postedState() {
  return window.__posted === true ? 'yes' : 'no';
}
