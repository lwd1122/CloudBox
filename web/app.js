
'use strict';
const $ = s => document.querySelector(s), app = $('#app'), modal = $('dialog'), pick = $('#pick');
const esc = s => String(s)
                     .replaceAll('&', '&amp;')
                     .replaceAll('<', '&lt;')
                     .replaceAll('>', '&gt;')
                     .replaceAll('"', '&quot;');
const icon = (key, size = 18) =>
    `<svg width="${size}" height="${size}" aria-hidden="true"><use href="#i-${key}"/></svg>`;
const brand = `<div class="brand"><i>${icon('cloud', 25)}</i>CloudBox</div>`;
const button = (a, t, k = '', cls = '') => `<button type="button" data-act="${a}" class="${
    cls}" title="${t}">${k ? icon(k) : ''}${t}</button>`;
const tool = (a, t, k, cls = '') => `<button type="button" data-act="${a}" title="${
    t}" aria-label="${t}" class="tool ${cls}">${icon(k)}</button>`;
const bytes = n => {
  let i = 0;
  while (n >= 1024 && i < 3) {
    n /= 1024;
    i++
  }
  return +n.toFixed(2) + ' ' + ['B', 'KiB', 'MiB', 'GiB'][i]
};
const stamp = n => new Date(n * 1000).toLocaleString('sv-SE').slice(0, 16);
const verbs = {
  register: '创建账号',
  login: '登录',
  begin: '开始上传',
  upload: '上传完成',
  move: '移动',
  trash: '移入回收站',
  restore: '还原',
  purge: '永久删除',
  rename: '重命名',
  mkdir: '创建目录',
  share: '创建分享',
  revoke: '撤销分享',
  favorite: '变更收藏',
  download: '发送文件',
  shared_download: '分享下载'
};
const errors = {
  credentials: '账号须为 3–32 位字母、数字、下划线或短横线，密码为 8–128 字节',
  incorrect: '账号或密码错误',
  unauthorized: '请重新登录',
  exists: '名称已被占用，请换一个名称',
  checksum: '分片校验失败，请重试',
  offset: '进度已变化，请重新选择文件续传',
  not_empty: '请先移走目录中的文件与未完成任务',
  quota: '空间不足或达到 2000 项上限，请清理回收站',
  invalid_file: '文件名无效、过长或文件超过 4 GiB',
  missing: '文件已不存在或链接已失效',
  folder: '文件夹不存在',
  storage: '写入失败，请检查磁盘空间',
  busy: '服务繁忙，请重试',
  unavailable: '当前状态无法执行此操作'
};
let data, view = 'all', currentDir = 0, filter = -1, sort = 'time', grid = false, query = '',
          active = null, resumeId = 0, timer, authMode = false;
const nav = [
  ['all', '全部文件', 'folder-closed'], ['fav', '我的收藏', 'star'],
  ['shares', '我的分享', 'link-2'], ['tasks', '传输列表', 'arrow-up-down'],
  ['bin', '回收站', 'trash-2'], ['log', '操作记录', 'history']
];
const cats = [
  ['文档', 'file-text', 'doc'], ['图片', 'image', 'img'], ['影音', 'play', 'media'],
  ['其他', 'archive', 'other']
];
const ext = n => n.name.toLowerCase().split('.').pop();
const cat = n => /^(md|txt|docx?|xlsx?|csv|pdf|pptx?|log|json|c|h)$/.test(ext(n)) ? 0 :
    /^(png|jpg|jpeg|webp|bmp|gif|svg)$/.test(ext(n))                              ? 1 :
    /^(mp4|mkv|avi|mov|mp3|m4a|wav|flac)$/.test(ext(n))                           ? 2 :
                                                                                    3;
const get = id => data.nodes.find(n => n.id === id);
const fileIcon = n => {
  const [, i, c] = cats[cat(n)];
  return `<i class="file ${n.folder ? 'dir' : c}">${icon(n.folder ? 'folder' : i, 22)}</i>`
};
function toast(t) {
  clearTimeout(timer);
  const el = $('#toast');
  el.textContent = t;
  el.classList.add('show');
  timer = setTimeout(() => el.classList.remove('show'), 3500)
}
async function api(path, body) {
  const init = body === undefined ? {} : {
    method: 'POST',
    headers: {'X-CloudBox': '1'},
    body: body instanceof Blob ? body : new URLSearchParams(body)
  };
  const res = await fetch('/api/' + path, init);
  const j = await res.json();
  if (!res.ok) {
    if (j.error === 'unauthorized' && data) {
      data = null;
      modal.close();
      auth()
    }
    throw new Error(errors[j.error] || '操作未完成，请刷新重试')
  }
  return j
}
function failure(e) {
  let el = modal.open ? $('#msg') : $('#authmsg');
  if (el)
    el.textContent = e.message;
  else
    toast(e.message)
}
function auth(register = false) {
  authMode = register;
  app.innerHTML = `<div class="login"><div class="intro">${
      brand}<div class="poster"><div class="art"><div class="back"></div><div class="paper p1">${
      icon(
          'image',
          34)}</div><div class="paper p2">${icon('file-text', 34)}</div><div class="paper p3">${
      icon(
          'play',
          32)}</div><div class="front">${icon('cloud', 54)}</div><b>${icon('check', 21)}</b></div>
 <h1>自己的文件，自己掌握。</h1><p>在本机整理、收藏和分享文件。<br>传输中断，也能从上次的位置继续。</p></div><small>${
      icon('hard-drive', 16)} 本地存储 · 仅在此设备访问</small></div>
 <div class="gate"><form id="auth">${brand}<h1>${register ? '创建本地账号' : '欢迎回来'}</h1>
 <p>${register ? '每个账号可使用 10 GiB 的逻辑空间' : '登录 CloudBox，打开你的文件空间'}</p>
 <label>账号<input name="username" autocomplete="username" required minlength="3" maxlength="32" pattern="[A-Za-z0-9_\\-]+" placeholder="字母、数字、下划线或短横线"></label>
 <label>密码<input name="password" type="password" required minlength="8" maxlength="128" autocomplete="${
      register ? 'new-password' : 'current-password'}" placeholder="至少 8 位"></label>
 <div class="error" id="authmsg"></div><button class="primary">${register ? '创建并进入' : '登录'}${
      icon('arrow-right')}</button>
 <div class="swap">${register ? '已有账号？' : '第一次使用？'}${
      button('switch', register ? '去登录' : '注册账号', '', 'link')}</div></form></div></div>`
}
function crumbs() {
  let path = [], id = currentDir;
  for (let i = 0; id && i < data.nodes.length; i++) {
    let n = get(id);
    if (!n) break;
    path.unshift(n);
    id = n.parent
  }
  return button('nav:all', '全部文件', '', 'link') +
      path.map(
              n => icon('chevron-right', 14) +
                  `<button data-act="open:${n.id}" class="link truncate">${esc(n.name)}</button>`)
          .join('')
}
function layout() {
  const used = data.nodes.reduce((v, n) => v + n.size, 0),
        pending = data.nodes.filter(n => n.received !== n.size).length;
  app.innerHTML = `<aside>${brand}<nav>${
      nav.map(
             ([key, t, i], idx) => (idx === 3 ? '<hr>' : '') +
                 button('nav:' + key, t + (key === 'tasks' && pending ? ' (' + pending + ')' : ''),
                        i, key === view ? 'sel' : ''))
          .join('')}</nav>
 <div class="space"><div>${icon('hard-drive')} 存储空间</div><progress max="${data.limit}" value="${
      used}"></progress><small>${bytes(used)} / ${bytes(data.limit)}</small></div>
 <div class="person"><strong>${esc(data.user[0].toUpperCase())}</strong><span class="truncate">${
      esc(data.user)}</span>${tool('logout', '退出登录', 'log-out')}</div></aside>
 <div class="main"><header><div class="search">${
      icon('search')}<input id="q" placeholder="搜索全部文件和文件夹" value="${
      esc(query)}" autocomplete="off"><kbd>/</kbd></div>
 ${tool('refresh', '刷新', 'refresh-cw')}${button('folder', '新建文件夹', 'folder-plus', 'line')}${
      button('upload', '上传文件', 'cloud-upload', 'primary')}</header>
 <section></section><div id="transfer"></div></div>`;
  list();
  progress()
}
function list() {
  let home = view === 'all' && !currentDir && !query,
      all = data.nodes.filter(n => !n.trash && n.received === n.size);
  let nodes = query     ? all.filter(n => n.name.toLowerCase().includes(query.toLowerCase())) :
      view === 'bin'    ? data.nodes.filter(n => n.trash) :
      view === 'tasks'  ? data.nodes.filter(n => n.size > n.received) :
      view === 'fav'    ? all.filter(n => n.fav) :
      view === 'shares' ? all.filter(n => n.link) :
      filter >= 0       ? all.filter(n => !n.folder && cat(n) === filter) :
                          all.filter(n => n.parent === currentDir);
  nodes.sort(
      (a, b) => b.folder - a.folder ||
          (sort === 'time'     ? b.mtime - a.mtime || b.id - a.id :
               sort === 'size' ? b.size - a.size :
                                 a.name.localeCompare(b.name, 'zh-CN')));
  const label = query ? '搜索结果' :
      filter >= 0     ? cats[filter][0] :
      currentDir      ? esc(get(currentDir)?.name || '') :
                        nav.find(v => v[0] === view)[1];
  let content = `${currentDir && !query ? `<div class="crumb">${crumbs()}</div>` : ''}
 <div class="title"><h1 class="truncate">${label}</h1>${
      view === 'log' && !query ? '' : `<small>${nodes.length} 项</small>`}</div>`;
  if (view === 'log' && !query) {
    $('section').innerHTML = content + '<p>当前账号最近 100 条记录</p>' +
        data.events
            .map(
                e => `<div class="log">${icon('activity')}<b>${
                    verbs[e.verb] || esc(e.verb)}</b><span class="truncate">${
                    esc(e.name)}</span><small>${stamp(e.ts)}</small></div>`)
            .join('');
    return
  }
  if (home)
    content += `<div class="categories">${
        cats.map(
                ([s, i, c], j) => `<button data-act="cat:${j}"><i class="file ${c}">${
                    icon(i, 22)}</i><span>${s}<small>${
                    all.filter(n => !n.folder && cat(n) === j).length} 个文件</small></span>${
                    icon('chevron-right', 16)}</button>`)
            .join('')}</div>`;
  if (view === 'shares' && !query)
    content += '<p>链接仅在本机有效。知道链接的人无需登录即可在到期前下载。</p>';
  if (view === 'tasks' && !query)
    content += '<p>显示未完成的上传。重新选择原文件后，系统会先校验已上传分片。</p>';
  if (view === 'bin' && !query) content += '<p>回收站仍占用空间。永久删除后无法还原。</p>';
  content += `<div class="toolbar">${
      filter >= 0 ? button('nav:all', '返回全部', 'arrow-left', 'link') :
                    '<b>' + (home ? '文件列表' : '浏览文件') +
              '</b>'}<div class="flex"></div><select id="sort" aria-label="排序">${
          [['time', '最新修改'], ['name', '名称排序'], ['size', '大小排序']]
              .map(([k, t]) => `<option value="${k}" ${sort === k ? 'selected' : ''}>${t}</option>`)
              .join('')}</select>${tool('list', '列表视图', 'list', grid ? '' : 'sel')}${
      tool('grid', '网格视图', 'layout-grid', grid ? 'sel' : '')}</div>`;
  if (!nodes.length)
    content += `<div class="empty"><i>${icon(query ? 'search' : 'folder-open', 40)}</i><h3>${
        query    ? '没有找到匹配文件' :
            home ? '把第一个文件放进来' :
                   '这里还没有内容'}</h3>${
        home ? `<p>拖放文件到这里，或点击右上角上传</p>${
                   button('seed', '创建示例文件', 'sparkles', 'link')}` :
               button('nav:all', '查看全部文件', 'arrow-left', 'link')}</div>`;
  else
    content += `<div class="${grid ? 'grid' : 'table'}">${
        grid ? '' :
               `<div class="tr labels"><span>名称</span><span>大小</span><span>${
                   view === 'shares' ?
                       '到期时间' :
                       '修改时间'}</span><span>操作</span></div>`}${nodes.map(row).join('')}</div>`;
  $('section').innerHTML = content;
}
function row(n) {
  const id = n.id, pending = n.received < n.size;
  const open = pending ? 'resume' : n.trash ? 'restore' : n.folder ? 'open' : 'preview';
  let tools = n.trash ?
      tool('restore:' + id, '还原', 'rotate-ccw') + tool('purge:' + id, '永久删除', 'trash-2') :
      pending ?
      button('resume:' + id, '续传', 'play', 'link') + tool('purge:' + id, '取消任务', 'x') :
      tool('favorite:' + id, n.fav ? '取消收藏' : '收藏', 'star', n.fav ? 'gold' : '') +
          (!n.folder ? tool('share:' + id, '分享', 'link-2', n.link ? 'sel' : '') +
                   tool('get:' + id, '下载', 'download') :
                       '') +
          tool('more:' + id, '更多操作', 'ellipsis');
  return `<div class="tr"><button class="name" data-act="${open}:${id}" title="${esc(n.name)}">${
      fileIcon(n)}<span class="truncate">${esc(n.name)}</span></button>
 <small>${
      n.folder ? '—' : (pending ? bytes(n.received) + ' / ' : '') + bytes(n.size)}</small><small>${
      stamp(view === 'shares' && n.expires ? n.expires : n.mtime)}</small><div class="actions">${
      tools}</div></div>`
}
async function refresh() {
  data = await api('state');
  if (currentDir && (!get(currentDir) || get(currentDir).trash)) currentDir = 0;
  layout()
}
function navigate(v = 'all', p = 0) {
  view = v;
  currentDir = p;
  filter = -1;
  query = '';
  layout()
}
function pop(title, body, yes = '', fn = null) {
  modal.innerHTML = `<form><div class="title"><h2 class="truncate">${esc(title)}</h2>${
      tool('close', '关闭', 'x')}</div>${body}<div id="msg" class="error"></div>${
      yes ? `<div class="foot">${button('close', '取消', '', 'line')}<button class="primary">${
                yes}</button></div>` :
            ''}</form>`;
  if (!modal.open) modal.showModal();
  modal.querySelector('form').onsubmit = async e => {
    e.preventDefault();
    if (!fn) return;
    let b = e.submitter;
    if (b) b.disabled = true;
    try {
      const next = await fn(Object.fromEntries(new FormData(e.target)));
      modal.close();
      await refresh();
      if (typeof next === 'function') next()
    } catch (err) {
      failure(err)
    } finally {
      if (b) b.disabled = false
    }
  };
}
const modify = (id, op, opts = {}) => api('action', {id, op, ...opts});
function share(n) {
  if (n.link) {
    let link = location.origin + '/s/' + n.link;
    pop('分享链接',
        `<p>${esc(n.name)} · ${stamp(n.expires)} 到期</p><input readonly id="url" value="${
            link}"><p>链接仅限本机，无需登录即可下载。</p>` +
            button('copy', '复制链接', 'copy', 'line'),
        '撤销分享', () => modify(n.id, 'revoke'))
  } else {
    pop('创建分享',
        `<p>${
            esc(n.name)}</p><label>链接有效期<select name="hours"><option value="1">1 小时</option><option value="24" selected>1 天</option><option value="168">7 天</option></select></label><p>仅限本机访问，请谨慎保管链接。</p>`,
        '生成链接', async v => {
          await modify(n.id, 'share', v);
          return () => { if (get(n.id)?.link) share(get(n.id)) }
        })
  }
}
async function preview(n) {
  const url = '/api/file?id=' + n.id;
  let body = `<p>${bytes(n.size)}　·　${stamp(n.mtime)}</p>`;
  if (n.size <= 8 * 1024 * 1024 && /^(png|jpeg|jpg|webp|gif)$/.test(ext(n))) {
    const blob = await (await fetch(url)).blob();
    const src = URL.createObjectURL(new Blob([blob], {type: 'image/' + ext(n)}));
    body += `<img class="preview" src="${src}">`;
    modal.addEventListener('close', () => URL.revokeObjectURL(src), {once: true})
  } else if (n.size <= 128 * 1024 && /^(txt|md|c|h|json|csv|log)$/.test(ext(n))) {
    body += '<pre>' + esc(await (await fetch(url)).text()) + '</pre>'
  } else
    body += `<div class="empty">${fileIcon(n)}<p>请下载后查看该文件</p></div>`;
  pop(n.name, body + button('get:' + n.id, '下载文件', 'download', 'primary'))
}

function progress() {
  const area = $('#transfer');
  if (!area) return;
  if (!active) {
    area.innerHTML = '';
    return
  }
  const {file, done, checking, paused} = active;
  area.innerHTML = `<div class="bar"><b class="truncate">${esc(file.name)}</b>${
      button(
          'pause', paused ? '暂停中' : '暂停', '',
          'link')}</div><progress max="${file.size || 1}" value="${done}"></progress><small>${
      checking ? '核对已上传内容' : '正在上传'}　${bytes(done)} / ${bytes(file.size)}</small>`
}
async function transfer(file, dest, id) {
  const partial = id ?
      get(id) :
      data.nodes.find(
          n => !n.trash && n.name === file.name && n.parent === dest && n.received < n.size);
  if (partial && (partial.name !== file.name || partial.size !== file.size))
    throw Error('请重新选择同名且大小相同的原文件');
  if (!crypto.subtle) throw Error('请使用新版浏览器并通过 127.0.0.1 访问');
  const task = active = {file, done: 0, paused: false, checking: !!partial};
  progress();
  const node = partial || await api('upload', {name: file.name, parent: dest, size: file.size});
  const state = partial ? await api('status?id=' + node.id) : {received: 0};
  const step = data.chunk;
  for (let off = 0; off < file.size; off += step) {
    if (task.paused) return false;
    const blob = file.slice(off, off + step);
    const hash = await crypto.subtle.digest('SHA-256', await blob.arrayBuffer());
    const sha = Array.from(new Uint8Array(hash), b => b.toString(16).padStart(2, '0')).join('');
    // Validate the committed prefix before sending any new bytes.
    if (off < state.received) {
      if (state.hashes[off / step] !== sha) throw Error('文件内容不符，已保留原有上传进度');
      task.done = off + blob.size;
    } else {
      task.checking = false;
      task.done = (await api(`chunk?id=${node.id}&offset=${off}&sha=${sha}`, blob)).received;
    }
    progress()
  }
  return true;
}
async function upload(files, id = 0, dest = currentDir) {
  if (!files.length) return;
  if (active) return toast('请等待本次上传完成，或先暂停');
  let count = 0, errors = [], paused = false;
  try {
    for (const file of files) {
      try {
        if (!await transfer(file, dest, id)) {
          paused = true;
          break
        }
        count++
      } catch (e) {
        errors.push(file.name + ' · ' + e.message);
        if (!data) break
      }
    }
  } finally {
    active = null;
    progress();
    if (data) {
      const keepTasks = paused || (id && errors.length);
      view = keepTasks ? 'tasks' : 'all';
      currentDir = keepTasks ? 0 : dest;
      query = '';
      filter = -1;
      await refresh()
    }
  }
  if (errors.length)
    pop('上传结果',
        `<p>完成 ${count} 项，失败 ${errors.length} 项</p><pre>${esc(errors.join('\n'))}</pre>`);
  else
    toast(paused ? '已暂停。请在传输列表中选择原文件续传' : '已上传 ' + count + ' 个文件')
}
async function examples() {
  if (active) return;
  await api('mkdir', {name: '实习准备', parent: 0});
  await api('mkdir', {name: '项目资料', parent: 0});
  const canvas = document.createElement('canvas');
  canvas.width = 800;
  canvas.height = 480;
  const ctx = canvas.getContext('2d');
  const bg = ctx.createLinearGradient(0, 0, 0, 480);
  bg.addColorStop(0, '#8acbff');
  bg.addColorStop(1, '#ffe2ae');
  ctx.fillStyle = bg;
  ctx.fillRect(0, 0, 800, 480);
  ctx.fillStyle = '#fffbdf';
  ctx.beginPath();
  ctx.arc(545, 192, 75, 0, Math.PI * 2);
  ctx.fill();
  ['#88add6', '#5484bd', '#1e4a8b'].forEach((c, i) => {
    ctx.fillStyle = c;
    ctx.beginPath();
    ctx.moveTo(0, 480);
    for (let x = 0; x <= 800; x++)
      ctx.lineTo(x, 265 + i * 66 + 54 * Math.sin(x / 127 + i * 3) + 10 * Math.sin(x / 42));
    ctx.lineTo(800, 480);
    ctx.fill()
  });
  const image = await new Promise(resolve => canvas.toBlob(resolve));
  await upload(
      [
        new File(
            [
              '# CloudBox\n\n从上传到下载\n\n1. 选择文件，浏览器按 1 MiB 切分。\n2. 核对每片 SHA-256，写入 SQLite。\n3. 中断后重新选择原文件，核对进度并续传。\n4. 下载后可对比原文件和副本。'
            ],
            '项目笔记.md'),
        new File(
            [
              '\ufeff阶段,任务,状态\n开发,分片上传,完成\n测试,断点恢复,完成\n复盘,整理面试笔记,进行中'
            ],
            '开发计划.csv'),
        new File([image], '远山日落.png')
      ],
      0, 0)
}
const field = name => `<label>名称<input name="name" value="${
    esc(name)}" required maxlength="200" autofocus placeholder="请输入名称"></label>`;
function folderPath(n) {
  let path = [n.name];
  while (n.parent) {
    n = get(n.parent);
    if (!n) break;
    path.unshift(n.name)
  }
  return esc(path.join(' / '))
}
async function act(key) {
  const [op, arg] = key.split(':'), id = Number(arg), n = id ? get(id) : null;
  switch (op) {
    case 'close':
      modal.close();
      break;
    case 'switch':
      auth(!authMode);
      break;
    case 'nav':
      navigate(arg);
      if (['log', 'tasks', 'shares'].includes(arg)) await refresh();
      break;
    case 'open':
      navigate('all', id);
      break;
    case 'cat':
      filter = id;
      list();
      break;
    case 'list':
    case 'grid':
      grid = op === 'grid';
      list();
      break;
    case 'refresh':
      await refresh();
      toast('文件列表已刷新');
      break;
    case 'logout':
      if (active) return toast('请先暂停上传');
      await api('logout', {});
      data = null;
      view = 'all';
      query = '';
      filter = -1;
      currentDir = 0;
      auth();
      break;
    case 'seed':
      await examples();
      break;
    case 'folder':
      pop('新建文件夹', field(''), '创建', async v => {
        await api('mkdir', {...v, parent: currentDir});
        view = 'all';
        filter = -1;
        query = ''
      });
      break;
    case 'upload':
    case 'resume':
      if (active) return toast('请先暂停当前上传');
      resumeId = id || 0;
      pick.multiple = !resumeId;
      pick.value = '';
      pick.click();
      break;
    case 'pause':
      if (active) {
        active.paused = true;
        progress()
      }
      break;
    case 'get':
      location.assign('/api/file?id=' + id);
      break;
    case 'preview':
      await preview(n);
      break;
    case 'share':
      share(n);
      break;
    case 'copy':
      $('#url').select();
      await navigator.clipboard.writeText($('#url').value);
      $('#msg').textContent = '链接已复制';
      break;
    case 'favorite':
    case 'restore':
      await modify(id, op);
      await refresh();
      break;
    case 'more':
      pop(n.name,
          `<div class="menu">${button('rename:' + id, '重命名', 'pencil')}${
              n.folder ? '' : button('move:' + id, '移动到', 'folder')}${
              button('trash:' + id, '移入回收站', 'trash-2', 'danger')}</div>`);
      break;
    case 'rename':
      pop('重命名', field(n.name), '保存', v => modify(id, op, v));
      break;
    case 'move':
      pop('移动到',
          `<label>目标文件夹<select name="parent"><option value="0">全部文件</option>${
              data.nodes.filter(f => !f.trash && f.folder)
                  .map(
                      f => `<option value="${f.id}" ${n.parent === f.id ? 'selected' : ''}>${
                          folderPath(f)}</option>`)
                  .join('')}</select></label>`,
          '移动', v => modify(id, op, v));
      break;
    case 'trash':
    case 'purge':
      if (active && n.received < n.size) return toast('请先暂停上传');
      pop(op === 'trash' ? '移入回收站？' : '永久删除？',
          `<p>${esc(n.name)}</p><p>${
              op === 'trash' ? '可在回收站中还原，已有分享会失效。' :
                               '文件内容及进度将被清除，此操作无法撤销。'}</p>`,
          '确认', () => modify(id, op));
      break;
  }
}
document.addEventListener('click', e => {
  const b = e.target.closest('[data-act]');
  if (!b) return;
  b.disabled = true;
  act(b.dataset.act).catch(failure).finally(() => b.disabled = false)
});
document.addEventListener('submit', async e => {
  if (e.target.id !== 'auth') return;
  e.preventDefault();
  const b = e.submitter;
  if (b) b.disabled = true;
  try {
    await api(authMode ? 'register' : 'login', Object.fromEntries(new FormData(e.target)));
    await refresh()
  } catch (err) {
    failure(err)
  } finally {
    if (b) b.disabled = false
  }
});
document.addEventListener('input', e => {
  if (e.target.id === 'q') {
    query = e.target.value.trim();
    list()
  }
});
document.addEventListener('change', e => {
  if (e.target.id === 'sort') {
    sort = e.target.value;
    list()
  }
});
document.addEventListener('keydown', e => {
  if (data && !modal.open && e.key === '/' && document.activeElement !== $('#q')) {
    e.preventDefault();
    $('#q').focus()
  }
});
pick.onchange = () =>
    upload([...pick.files], resumeId, resumeId ? get(resumeId)?.parent : currentDir).catch(failure);
document.ondragover = e => e.preventDefault();
document.ondrop = e => {
  e.preventDefault();
  if (data && !modal.open) upload([...e.dataTransfer.files]).catch(failure)
};
refresh().catch(err => {
  auth();
  if (err.message !== errors.unauthorized) failure(err)
});
