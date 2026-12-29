#pragma once

// No external resources. An iPhone connected to the setup AP can be offline.
static const char PORTAL_START[] = R"HTML(<!doctype html>
<html lang="ru"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>MIBDash · Диагностика</title>
<style>
*{box-sizing:border-box}
body{color-scheme:dark;background:#0d1015;color:#f5f7fc;font:16px -apple-system,BlinkMacSystemFont,Arial,sans-serif;max-width:470px;margin:auto;padding:22px 18px 36px}
header,summary,.row{display:flex;align-items:center;justify-content:space-between;gap:8px}
header{border-left:4px solid #ee334b;padding-left:10px;margin-bottom:22px;font-size:19px;font-weight:700}
small,label,p,.unit{color:#aeb9cb;font-size:14px;line-height:1.4;font-weight:400}
section,details{border:1px solid #303846;background:#181e27;border-radius:15px;padding:17px}
.row{font-size:14px;font-weight:600;border-bottom:1px solid #333c4a;padding-bottom:15px}
#state{text-align:right;color:#ffca74}
#state[data-mode=ok]{color:#66e2b1}
#state[data-mode=err]{color:#ff9199}
#rpm{font-size:68px;font-weight:600;letter-spacing:-2px;font-variant-numeric:tabular-nums}
.reading{margin:16px 0 4px;text-align:center}
#detail{margin:0 0 5px;text-align:center;font-size:14px;color:#b9c8dc}
p{margin:16px 2px}
details{margin-top:20px}
summary{font-weight:600;cursor:pointer}
summary:after{content:'+';color:#abbcd2}
details[open] summary:after{content:'−'}
label{display:block;margin:17px 0 6px}
input,select,button{border-radius:9px;padding:13px;width:100%;font:inherit;color:#fff}
input,select{background:#0d1118;border:1px solid #3d4858}
button{font-weight:600;border:0;background:#303a4a;cursor:pointer}
#save{margin-top:18px;background:#c92540}
</style>
<header>MIBDash <small>)HTML";
static const char PORTAL_FORM[] = R"HTML(</small></header>
<section aria-label="Диагностика">
<div class="row">vLinker · BLE <span id="state" role="status">Проверка…</span></div>
<div class="reading"><span id="rpm">—</span> <span class="unit">об/мин</span></div>
<div id="detail">Ожидаем данные двигателя</div>
</section>
<p>На время диагностики передача данных на приборку приостановлена.</p>
<form method="post" action="/restart"><button>Вернуться к приборке</button></form>
<details><summary>Автомобиль и подключение</summary>
<form method="post" action="/save">
<label for="vehicle">Профиль автомобиля</label>
<select id="vehicle" name="vehicle" required>)HTML";
static const char PORTAL_WIFI[] = R"HTML(</select>
<p>Для CDUD сначала выберите «3.0 TDI CDUD · только двигатель». Для других неизвестных двигателей начните с OBD-II. Вариант 4G требует совместимой коробки, спортдифференциала и пневмоподвески.</p>
<label for="ssid">Wi-Fi автомобиля</label>
<input id="ssid" name="ssid" required autocapitalize="none" spellcheck="false" value=")HTML";

static const char PORTAL_END[] = R"HTML(">
<button id="save" type="submit">Сохранить и перезапустить</button></form></details>
<script>
const state = document.getElementById('state'), rpm = document.getElementById('rpm');
const detail = document.getElementById('detail');
const labels = {idle:'Ожидание', scanning:'Поиск…', missing:'Не найден', connecting:'Подключение…',
  failed:'Сбой подключения', init:'Проверка адаптера…', rejected:'Нет ответа адаптера',
  lost:'Соединение потеряно', connected:'Подключён', error:'Ошибка диагностики', offline:'Нет связи с ESP'};
function show(data) {
  const linked = data.state === 'connected';
  const valid = linked && Number.isInteger(data.rpm) && data.rpm >= 0;
  state.textContent = labels[data.state] || labels.error;
  state.dataset.mode = linked ? 'ok' : (['scanning','idle','connecting','init'].includes(data.state) ? 'wait' : 'err');
  rpm.textContent = valid ? String(data.rpm) : '—';
  detail.textContent = valid ? 'Обороты двигателя' : linked ? 'Нет свежих данных двигателя' :
    data.state === 'offline' ? 'Проверьте сеть AudiCREC-Setup' : 'Ожидаем данные двигателя';
}
let busy = false, last = 0;
async function refresh() {
  if (busy || document.hidden) return;
  busy = true;
  const ctrl = new AbortController();
  const timer = setTimeout(() => ctrl.abort(), 1800);
  try {
    const res = await fetch('/status', {cache:'no-store', signal:ctrl.signal});
    if (!res.ok) throw Error();
    const data = await res.json();
    last = Date.now();
    show(data);
  } catch {
    show({state:'offline'});
  } finally {
    clearTimeout(timer);
    busy = false;
  }
}
document.addEventListener('visibilitychange', () => {
  show({state:'offline'});
  if (!document.hidden) refresh();
});
setInterval(() => {
  if (last && Date.now() - last > 2000) show({state:'offline'});
  refresh();
}, 500);
refresh();
</script></html>)HTML";
