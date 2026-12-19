addToLibrary({
  $EacpWebAlerts__deps: ['$callUserCallback', 'eacp_web_alert_answered'],
  $EacpWebAlerts: {
    open: new Map(),

    icons: [
      { glyph: 'i', colour: '#2f7de1' },
      { glyph: '!', colour: '#d99a00' },
      { glyph: '!', colour: '#d93025' },
    ],

    style: `
      .eacp-alert {
        color-scheme: light dark;
        background: Canvas;
        color: CanvasText;
        border: none;
        border-radius: 12px;
        padding: 20px 22px 16px;
        width: min(26rem, calc(100vw - 2rem));
        box-sizing: border-box;
        font: 14px/1.45 system-ui, -apple-system, "Segoe UI", sans-serif;
        box-shadow: 0 12px 40px rgba(0, 0, 0, .35);
      }
      .eacp-alert::backdrop { background: rgba(0, 0, 0, .35); }
      .eacp-alert-head { display: flex; gap: 12px; align-items: flex-start; }
      .eacp-alert-icon {
        flex: none;
        width: 28px;
        height: 28px;
        border-radius: 50%;
        color: #fff;
        font: bold 17px/28px system-ui, sans-serif;
        text-align: center;
      }
      .eacp-alert-title { font-weight: 600; font-size: 15px; margin: 3px 0 6px; }
      .eacp-alert-message {
        white-space: pre-wrap;
        overflow-wrap: anywhere;
        opacity: .85;
      }
      .eacp-alert-buttons {
        display: flex;
        flex-direction: row-reverse;
        flex-wrap: wrap;
        gap: 8px;
        margin-top: 18px;
      }
      .eacp-alert-buttons button {
        font: inherit;
        padding: 6px 16px;
        border-radius: 7px;
        border: 1px solid rgba(128, 128, 128, .45);
        background: transparent;
        color: inherit;
        cursor: pointer;
      }
      .eacp-alert-buttons button.eacp-alert-default {
        background: #0a64d6;
        border-color: #0a64d6;
        color: #fff;
      }
      .eacp-alert-buttons button:focus-visible {
        outline: 2px solid #4c9bff;
        outline-offset: 2px;
      }`,

    hasDom() {
      return typeof document !== 'undefined' && !!document.body;
    },

    installStyle() {
      if (document.getElementById('eacp-alert-style')) return;
      const style = document.createElement('style');
      style.id = 'eacp-alert-style';
      style.textContent = EacpWebAlerts.style;
      document.head.appendChild(style);
    },

    element(tag, className, text) {
      const element = document.createElement(tag);
      if (className) element.className = className;
      if (text !== undefined) element.textContent = text;
      return element;
    },

    head(icon, title, message) {
      const badge = EacpWebAlerts.element('div', 'eacp-alert-icon',
                                          EacpWebAlerts.icons[icon].glyph);
      badge.style.background = EacpWebAlerts.icons[icon].colour;
      badge.setAttribute('aria-hidden', 'true');

      const text = EacpWebAlerts.element('div');
      text.append(EacpWebAlerts.element('div', 'eacp-alert-title', title),
                  EacpWebAlerts.element('div', 'eacp-alert-message', message));

      const head = EacpWebAlerts.element('div', 'eacp-alert-head');
      head.append(badge, text);
      return head;
    },

    show(id, title, message, icon, labels, defaultButton, cancelButton) {
      if (!EacpWebAlerts.hasDom()) return 0;

      EacpWebAlerts.installStyle();

      const dialog = EacpWebAlerts.element('dialog', 'eacp-alert');
      dialog.setAttribute('role', 'alertdialog');
      dialog.appendChild(EacpWebAlerts.head(icon, title, message));

      let answered = false;
      const answer = button => {
        if (answered) return;
        answered = true;
        EacpWebAlerts.open.delete(id);
        if (dialog.open) dialog.close();
        dialog.remove();
        callUserCallback(() => _eacp_web_alert_answered(id, button));
      };

      const row = EacpWebAlerts.element('div', 'eacp-alert-buttons');
      let focused = null;
      labels.forEach((label, index) => {
        const button = EacpWebAlerts.element('button', '', label);
        button.type = 'button';
        button.onclick = () => answer(index);
        if (index === defaultButton) {
          button.className = 'eacp-alert-default';
          focused = button;
        }
        row.appendChild(button);
      });
      dialog.appendChild(row);

      dialog.addEventListener('cancel', event => {
        event.preventDefault();
        if (cancelButton >= 0) answer(cancelButton);
      });
      dialog.addEventListener('close', () => answer(-1));

      EacpWebAlerts.open.set(id, () => {
        answered = true;
        dialog.remove();
      });

      document.body.appendChild(dialog);
      dialog.showModal();
      if (focused) focused.focus();
      return 1;
    },

    removeAll() {
      EacpWebAlerts.open.forEach(remove => remove());
      EacpWebAlerts.open.clear();
    },
  },

  eacp_web_show_alert__deps: ['$EacpWebAlerts', '$UTF8ToString', '$getValue'],
  eacp_web_show_alert: (id, title, message, icon, labels, count, defaultButton,
                        cancelButton) => {
    const labelTexts = [];
    for (let index = 0; index < count; ++index)
      labelTexts.push(UTF8ToString(getValue(labels + index * {{{ POINTER_SIZE }}}, '*')));
    return EacpWebAlerts.show(id, UTF8ToString(title), UTF8ToString(message), icon,
                              labelTexts, defaultButton, cancelButton);
  },

  eacp_web_remove_alerts__deps: ['$EacpWebAlerts'],
  eacp_web_remove_alerts: () => EacpWebAlerts.removeAll(),
});
