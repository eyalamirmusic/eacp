function consumeKey(type, key) {
  window.addEventListener(type, function (e) {
    if (e.key === key)
      e.preventDefault();
  });
  return true;
}

function consumeKeyDown(key) {
  return consumeKey('keydown', key);
}

function consumeKeyUp(key) {
  return consumeKey('keyup', key);
}

function dispatchKey(target, type, key, keyCode) {
  var element = target === 'field' ? document.getElementById('field') : window;
  element.dispatchEvent(new KeyboardEvent(type, {
    key: key,
    keyCode: keyCode,
    bubbles: true,
    cancelable: true,
  }));
  return true;
}

function focusField() {
  document.getElementById('field').focus();
  return true;
}

function blurField() {
  document.getElementById('field').blur();
  return true;
}
