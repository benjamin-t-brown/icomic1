'use strict';

// Minimal browser/DOM/SoundJS shim for running comic.js + main.compiled.js inside QuickJS + SDL2.
globalThis.window = globalThis;

globalThis.console = {
  log: (...args) => _nativeLog(0, args.map(String).join(' ')),
  warn: (...args) => _nativeLog(1, args.map(String).join(' ')),
  error: (...args) => _nativeLog(2, args.map(String).join(' ')),
};

const _listeners = {};
window.scrollTo = () => {};
window.addEventListener = (type, cb) => {
  if (!_listeners[type]) _listeners[type] = [];
  _listeners[type].push(cb);
};

window._dispatchKey = (code) => {
  const list = _listeners['keydown'] || [];
  const ev = { which: code, _which: code, target: { id: '' }, preventDefault: () => {} };
  for (const cb of list) cb(ev);
};

window.container = { style: { height: '128px' } };

function makeSceneContext() {
  return {
    canvas: { width: 400, height: 400 },
    fillStyle: 'black',
    font: '16px monospace',
    textAlign: 'left',
    textBaseline: 'hanging',
    globalAlpha: 1.0,
    fillRect(x, y, w, h) {
      _nativeSceneFillRect(x, y, w, h, String(this.fillStyle), Number(this.globalAlpha));
    },
    drawImage(img, sx, sy, sw, sh, dx, dy, dw, dh) {
      if (!img || img._id === undefined) return;
      _nativeSceneDrawImage(
        img._id,
        sx, sy, sw, sh,
        dx, dy, dw, dh,
        Number(this.globalAlpha)
      );
    },
    fillText(text, x, y) {
      _nativeSceneFillText(
        String(text),
        x, y,
        String(this.font),
        String(this.fillStyle),
        String(this.textAlign),
        Number(this.globalAlpha)
      );
    },
    measureText(text) {
      return { width: String(text).length * 9.6 };
    },
  };
}

const _sceneCtx = makeSceneContext();
const _dialogCtx = {
  canvas: { width: 400, height: 124 },
  fillStyle: 'black',
  font: '16px monospace',
  textAlign: 'left',
  textBaseline: 'hanging',
  globalAlpha: 1.0,
  fillRect() {},
  fillText() {},
  measureText(text) {
    return { width: String(text).length * 9.6 };
  },
};

const _canvasElem = {
  width: 400,
  height: 400,
  onclick: null,
  touchend: null,
  mousedown: null,
  getContext: () => _sceneCtx,
};

const _canvas2Elem = {
  width: 400,
  height: 124,
  getContext: () => _dialogCtx,
};

const _buttonsElem = {
  _html: '',
  get innerHTML() {
    return this._html;
  },
  set innerHTML(val) {
    this._html = String(val || '');
    if (!this._html.trim()) {
      _nativeSetChoices([]);
      return;
    }
    const choices = [];
    const re = /<div[^>]*>([\s\S]*?)<\/div>/g;
    let m;
    while ((m = re.exec(this._html)) !== null) {
      choices.push(m[1].replace(/<[^>]+>/g, '').trim());
    }
    _nativeSetChoices(choices);
  },
};

const _loadingStyle = {
  _display: 'none',
  get display() {
    return this._display;
  },
  set display(v) {
    this._display = String(v);
    if (this._display === 'block') {
      _nativeSetAppState(1); // LOADING
    } else if (this._display === 'none') {
      _nativeSetAppState(2); // PLAYING
    }
  },
};
const _loadingElem = { style: _loadingStyle };
const _soundImgElem = { src: '', onclick: null };

globalThis.document = {
  getElementById(id) {
    switch (id) {
      case 'canvas': return _canvasElem;
      case 'canvas2': return _canvas2Elem;
      case 'buttons': return _buttonsElem;
      case 'loading': return _loadingElem;
      case 'soundimg': return _soundImgElem;
      default: return { style: {}, innerHTML: '' };
    }
  },
};

// Async image loader: queues images to be loaded incrementally by C++ without freezing the UI.
globalThis.Image = class Image {
  constructor() {
    this.width = 0;
    this.height = 0;
    this._id = -1;
    this.onload = null;
    this._src = '';
  }
  get src() {
    return this._src;
  }
  set src(url) {
    this._src = String(url);
    _nativeQueueImage(this._src, (info) => {
      this._id = info.id;
      this.width = info.width;
      this.height = info.height;
      if (this.onload) this.onload();
    });
  }
};

// Minimal createjs.Sound shim backed by streaming SDL_mixer Mix_Music
let _soundFileLoadCb = null;
const _soundInstances = {};

window.createjs = {
  Sound: {
    alternateExtensions: ['ogg', 'aac'],
    initializeDefaultPlugins() {
      return true;
    },
    on(event, cb) {
      if (event === 'fileload') _soundFileLoadCb = cb;
    },
    registerSounds(list, basePath) {
      for (const item of list) {
        const fullPath = basePath + item.src;
        _nativeLoadSound(item.id, fullPath);
        setTimeout(() => {
          if (_soundFileLoadCb) {
            _soundFileLoadCb({ id: item.id, src: fullPath });
          }
        }, 0);
      }
    },
    play(id) {
      if (!_soundInstances[id]) {
        const inst = {
          _id: id,
          _vol: 1.0,
          isplaying: false,
          get volume() {
            return this._vol;
          },
          set volume(v) {
            this._vol = Number(v);
            _nativeSetSoundVolume(this._id, this._vol);
          },
          play() {
            this.isplaying = true;
            _nativePlaySound(this._id);
          },
          stop() {
            this.isplaying = false;
            _nativeStopSound(this._id);
          },
          on() {},
        };
        _soundInstances[id] = inst;
      }
      return _soundInstances[id];
    },
  },
};

// Called after comic.js + main.compiled.js are evaluated
window._postInitNative = () => {
  if (window.core) {
    window.core.drawText = (text) => {
      _nativeSetDialog(String(text || ''));
    };
    const origSay = window.core.say.bind(window.core);
    window.core.say = (text, cb) => {
      _nativeSetChoices([]);
      return origSay(text, cb);
    };
    const origExit = window.core.exit.bind(window.core);
    window.core.exit = () => {
      _nativeSetDialog('The End. Thanks for reading!');
      _nativeSetChoices([]);
      return origExit();
    };
  }
  if (window.scene) {
    window.scene.is_sound_enabled = true;
    _nativeSetSoundEnabled(true);
  }
  _nativeSetAppState(0); // INTRO
};

window._nativeClickStartOrAdvance = () => {
  if (_canvasElem.onclick) {
    _nativeSetAppState(1); // LOADING
    _canvasElem.onclick();
    return true;
  }
  return false;
};

window._nativeChooseIndex = (oneBasedIndex) => {
  if (typeof window.button_event === 'function') {
    window.button_event(oneBasedIndex);
  }
};

window._nativeToggleSound = () => {
  if (_soundImgElem.onclick) {
    _soundImgElem.onclick({ stopPropagation: () => {}, preventDefault: () => {} });
    if (window.scene) {
      _nativeSetSoundEnabled(!!window.scene.is_sound_enabled);
    }
  }
};
