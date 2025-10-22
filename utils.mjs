// utils.mjs
/**
 * Декодирует Unicode escape-последовательности (\u043c → м)
 * @param {string} str
 * @returns {string}
 */
export function decodeUnicode(str) {
  if (typeof str !== 'string') return str;
  return str.replace(/\\u([0-9a-fA-F]{4})/g, (_, hex) =>
    String.fromCodePoint(parseInt(hex, 16))
  );
}

/**
 * Безопасное извлечение вложенного свойства по пути
 * @param {object} obj
 * @param {string} path - например "message.chat_id"
 * @param {*} defaultValue
 * @returns {*}
 */
export function get(obj, path, defaultValue = null) {
  return path.split('.').reduce((acc, key) =>
    acc && typeof acc === 'object' ? acc[key] : undefined, obj
  ) ?? defaultValue;
}

/**
 * Очистка строки для безопасного имени файла
 * @param {string} title
 * @returns {string}
 */
export function sanitizeFilename(title) {
  return title
    .replace(/[<>:"/\\|?*\x00-\x1F]/g, '_')
    .replace(/\s+/g, '_')
    .substring(0, 100)
    .replace(/^_+|_+$/g, '');
}

/**
 * Форматирует сообщение для отправки в Telegram
 * @param {object} data — распарсенные данные
 * @returns {string}
 */
export function formatTelegramMessage(data) {
  const date = new Date(data.timestamp).toLocaleString('ru-RU', {
    day: '2-digit',
    month: '2-digit',
    year: 'numeric',
    hour: '2-digit',
    minute: '2-digit'
  });

  let text = `📆 <b>${date}</b>\n`;
  if (data.chat_title && data.chat_title !== 'unknown') {
    text += `📬 От: <b>${data.chat_title}</b>\n`;
  }
  if (data.forwarded_from && data.forwarded_from !== 'none') {
    text += `🔄 Переслано от: <i>${data.forwarded_from}</i>\n`;
  }
  if (data.url) {
    text += `\n🔗 ${data.url}\n`;
  }
  if (data.text) {
    text += `\n${data.text}\n`;
  }
  text += `\n— <i>OXXYEN STORAGE</i>`;
  return text;
}