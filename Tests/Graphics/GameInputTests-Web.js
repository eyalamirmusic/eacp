addToLibrary({
  eacp_test_game_input_install_fake_pads: () => {
    globalThis.eacpFakeGamepads = [];
    if (typeof navigator === 'undefined') globalThis.navigator = {};
    navigator.getGamepads = () => globalThis.eacpFakeGamepads;
  },

  eacp_test_game_input_remove_fake_pads: () => {
    delete navigator.getGamepads;
    delete globalThis.eacpFakeGamepads;
  },

  eacp_test_game_input_plug_fake_pad__deps: ['$UTF8ToString'],
  eacp_test_game_input_plug_fake_pad: (index, name, mapping) => {
    const buttons = [];
    for (let i = 0; i < 17; ++i) buttons.push({ pressed: false, value: 0 });
    globalThis.eacpFakeGamepads[index] = {
      id: UTF8ToString(name),
      mapping: UTF8ToString(mapping),
      index,
      connected: true,
      timestamp: 0,
      axes: [0, 0, 0, 0],
      buttons,
    };
  },

  eacp_test_game_input_unplug_fake_pad: (index) => {
    globalThis.eacpFakeGamepads[index] = null;
  },

  eacp_test_game_input_set_fake_button: (index, button, pressed) => {
    globalThis.eacpFakeGamepads[index].buttons[button] = {
      pressed: !!pressed,
      value: pressed ? 1 : 0,
    };
  },

  eacp_test_game_input_set_fake_axis: (index, axis, value) => {
    globalThis.eacpFakeGamepads[index].axes[axis] = value;
  },
});
