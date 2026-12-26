export const sites = {
  chatgpt: { name: 'ChatGPT', url: 'https://chatgpt.com/' },
  gemini: { name: 'Gemini', url: 'https://gemini.google.com/app' },
  doubao: { name: '豆包', url: 'https://www.doubao.com/chat/' },
};

const pattern = /\{\{\s*([^{}\s][^{}]*?)\s*\}\}/g;
export function variables(content) {
  return [...new Set(Array.from(content.matchAll(pattern), (m) => m[1]))];
}

const pad = (n) => String(n).padStart(2, '0');
export function automatic(key, now) {
  const date = [now.getFullYear(), pad(now.getMonth() + 1), pad(now.getDate())].join('-');
  const time = [now.getHours(), now.getMinutes(), now.getSeconds()].map(pad).join(':');
  switch (key.toLowerCase()) {
    case '日期':
    case '当前日期':
    case '今天':
    case 'date':
    case 'today':
      return date;
    case '时间':
    case '当前时间':
    case 'time':
      return time;
    case '日期时间':
    case '当前日期时间':
    case 'datetime':
    case 'now':
      return date + ' ' + time;
    case '星期':
    case 'weekday':
      return '星期' + '日一二三四五六'[now.getDay()];
  }
}

export function render(content, values, now) {
  const params = new Map(values);
  const result = content.replace(pattern, (_, key) => {
    const value = automatic(key, now) ?? params.get(key);
    if (!value?.trim()) throw Error('缺少参数：' + key);
    return value;
  });
  if (!result.trim() || /\{\{[^{}]*\}\}/.test(result)) throw Error('模板为空或仍含占位符');
  return result;
}

export async function fingerprint(content) {
  const bytes = await crypto.subtle.digest('SHA-256', new TextEncoder().encode(content));
  return Array.from(new Uint8Array(bytes), (n) => n.toString(16).padStart(2, '0')).join('');
}

// Recompute wall time rather than repeating every 24 hours across DST changes.
export function nextRun({ days, time }, after) {
  if (!/^([01]\d|2[0-3]):[0-5]\d$/.test(time)) throw Error('请选择执行时间');
  const [hour, minute] = time.split(':').map(Number);
  for (let offset = 0; offset <= 7; offset++) {
    const date = new Date(after);
    date.setDate(date.getDate() + offset);
    date.setHours(hour, minute, 0, 0);
    if (days.includes(date.getDay()) && date.getTime() > after) return date.getTime();
  }
  throw Error('请至少选择一天');
}
