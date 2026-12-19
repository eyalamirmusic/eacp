// Every helper is synchronous: AppDriver reads the script's last expression.
(function() {
  if (window.__test) return;

  function $(sel) {
    var el = document.querySelector(sel);
    if (!el) throw new Error("__test: element not found: " + sel);
    return el;
  }

  function fireMouse(el, type) {
    var rect = el.getBoundingClientRect();
    el.dispatchEvent(new MouseEvent(type, {
      bubbles: true, cancelable: true, view: window,
      clientX: rect.left + rect.width / 2,
      clientY: rect.top + rect.height / 2,
    }));
  }

  function serializeEl(el) {
    var attrs = {};
    for (var i = 0; i < el.attributes.length; i++) {
      attrs[el.attributes[i].name] = el.attributes[i].value;
    }
    var kids = [];
    for (var j = 0; j < el.children.length; j++) {
      kids.push(serializeEl(el.children[j]));
    }
    return {
      tagName: (el.tagName || '').toLowerCase(),
      attributes: attrs,
      textContent: (el.textContent || '').trim(),
      value: (el.value != null ? String(el.value) : ''),
      checked: !!el.checked,
      children: kids,
    };
  }

  function setNativeValue(el, value) {
    var proto = Object.getPrototypeOf(el);
    var desc = Object.getOwnPropertyDescriptor(proto, 'value');
    if (desc && desc.set) desc.set.call(el, value);
    else el.value = value;
  }

  window.__test = {
    click: function(sel) {
      var el = $(sel);
      fireMouse(el, 'mousedown');
      fireMouse(el, 'mouseup');
      el.click();
      return true;
    },
    fill: function(sel, value) {
      var el = $(sel);
      el.focus();
      setNativeValue(el, String(value));
      el.dispatchEvent(new Event('input', { bubbles: true }));
      el.dispatchEvent(new Event('change', { bubbles: true }));
      return true;
    },
    press: function(sel, key) {
      var el = $(sel);
      el.focus();
      var opts = { bubbles: true, cancelable: true, key: key };
      el.dispatchEvent(new KeyboardEvent('keydown', opts));
      el.dispatchEvent(new KeyboardEvent('keyup', opts));
      return true;
    },
    submit: function(sel) {
      var el = $(sel);
      if (typeof el.requestSubmit === 'function') el.requestSubmit();
      else el.submit();
      return true;
    },
    text: function(sel) {
      return ($(sel).textContent || '').trim();
    },
    attr: function(sel, name) {
      return $(sel).getAttribute(name);
    },
    exists: function(sel) {
      return !!document.querySelector(sel);
    },
    count: function(sel) {
      return document.querySelectorAll(sel).length;
    },
    valueJson: function(value) {
      return JSON.stringify({value: value});
    },
    evaluate: function(expr) {
      return Function('"use strict"; return (' + expr + ');')();
    },
    dom: function(sel) {
      if (sel == null || sel === '') return document.documentElement.outerHTML;
      return $(sel).outerHTML;
    },
    queryNode: function(sel) {
      var el = document.querySelector(sel);
      return el ? serializeEl(el) : null;
    },
    queryNodes: function(sel) {
      return Array.prototype.map.call(
        document.querySelectorAll(sel), serializeEl);
    }
  };
})();
