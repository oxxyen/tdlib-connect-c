// parser.mjs
import fs from 'fs/promises';
import path from 'path';
import { fileURLToPath } from 'url';
import { createClient } from 'redis';
import { parse } from 'dotenv';
import {
  decodeUnicode,
  get,
  sanitizeFilename,
  formatTelegramMessage
} from './utils.mjs';

const __filename = fileURLToPath(import.meta.url);
const __dirname = path.dirname(__filename);

// === Загрузка конфигурации из .env ===
const envPath = path.join(__dirname, '.env');
let BOT_TOKEN, TARGET_CHANNEL, REDIS_HOST, REDIS_PORT;

try {
  const envContent = await fs.readFile(envPath, 'utf8');
  const envConfig = parse(envContent);
  BOT_TOKEN = envConfig.BOT_TOKEN;
  TARGET_CHANNEL = envConfig.TARGET_CHANNEL;
  REDIS_HOST = envConfig.REDIS_HOST || '127.0.0.1';
  REDIS_PORT = parseInt(envConfig.REDIS_PORT, 10) || 6379;
} catch (err) {
  console.error('❌ Не удалось загрузить .env:', err.message);
  process.exit(1);
}

// === Пути ===
const INPUT_DIR = path.join(__dirname, 'build', 'data', 'unknown');
const OUTPUT_DIR = path.join(__dirname, 'parsed_clean');
const LOG_FILE = path.join(__dirname, 'parser.log');

// === Глобальные состояния ===
let redisClient = null;
let isShuttingDown = false;

// === Логирование ===
async function log(message) {
  const line = `[${new Date().toISOString()}] ${message}\n`;
  await fs.appendFile(LOG_FILE, line, 'utf8');
  console.log(line.trim());
}

// === Отправка в Telegram ===
async function sendToTelegram(text) {
  if (!BOT_TOKEN || !TARGET_CHANNEL) {
    await log('⚠️ Пропущена отправка: не заданы BOT_TOKEN или TARGET_CHANNEL');
    return false;
  }

  const url = `https://api.telegram.org/bot${BOT_TOKEN}/sendMessage`;
  const payload = {
    chat_id: TARGET_CHANNEL,
    text: text,
    parse_mode: 'HTML',
    disable_web_page_preview: true
  };

  try {
    const res = await fetch(url, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(payload)
    });
    const result = await res.json();
    if (!result.ok) {
      await log(`❌ Telegram API error: ${result.description || result.error_code}`);
      return false;
    }
    return true;
  } catch (err) {
    await log(`💥 Ошибка отправки в Telegram: ${err.message}`);
    return false;
  }
}

// === Redis: проверка дубликата ===
async function isDuplicate(messageId) {
  if (!redisClient) return false;
  try {
    const exists = await redisClient.exists(`msg:${messageId}`);
    return exists === 1;
  } catch (err) {
    await log(`⚠️ Redis (проверка): ${err.message}`);
    return false;
  }
}

// === Redis: пометить как обработанное ===
async function markAsProcessed(messageId) {
  if (!redisClient) return;
  try {
    await redisClient.setEx(`msg:${messageId}`, 2592000, '1'); // 30 дней
  } catch (err) {
    await log(`⚠️ Redis (сохранение): ${err.message}`);
  }
}

// === Парсинг одного файла ===
async function parseMessageFile(filePath) {
  try {
    const content = await fs.readFile(filePath, 'utf8');
    const data = JSON.parse(content);

    let rawUpdate, originalText, messageId;

    if (data.raw && typeof data.raw === 'object') {
      rawUpdate = data.raw;
      originalText = decodeUnicode(data.text);
      messageId = get(rawUpdate, 'message.id');
    } else if (data['@type'] === 'updateNewMessage') {
      rawUpdate = data;
      originalText = decodeUnicode(get(rawUpdate, 'message.content.text.text', ''));
      messageId = get(rawUpdate, 'message.id');
    } else {
      throw new Error('Unsupported format');
    }

    if (!messageId) {
      await log(`⚠️ Пропущен файл без message.id: ${filePath}`);
      return;
    }

    if (await isDuplicate(messageId)) {
      await log(`⏭️ Дубликат message.id=${messageId}. Пропуск.`);
      return;
    }

    // Извлечение данных
    const chatId = get(rawUpdate, 'message.chat_id');
    const date = get(rawUpdate, 'message.date');
    const forwardedFrom = get(rawUpdate, 'message.forward_info.origin.author_signature', 'none');
    const entities = get(rawUpdate, 'message.content.text.entities', []);

    let url = '', cleanText = originalText;
    const firstUrlEntity = entities.find(
      e => e?.type?.['@type'] === 'textEntityTypeUrl' && e.offset === 0
    );
    if (firstUrlEntity) {
      url = originalText.substring(0, firstUrlEntity.length);
      cleanText = originalText.substring(firstUrlEntity.length).trim();
    }

    let chatTitle = get(rawUpdate, 'message.chat.title', 'unknown');
    if (chatTitle === 'unknown') {
      chatTitle = get(rawUpdate, 'message.forward_info.origin.chat.title', 'unknown');
    }

    const result = {
      timestamp: date ? new Date(date * 1000).toISOString() : new Date().toISOString(),
      chat_id: chatId,
      chat_title: decodeUnicode(chatTitle),
      url: url,
      text: cleanText,
      forwarded_from: decodeUnicode(forwardedFrom),
      source_file: path.relative(INPUT_DIR, filePath)
    };

    // Отправка
    const telegramText = formatTelegramMessage(result);
    const sent = await sendToTelegram(telegramText);
    if (sent) {
      await markAsProcessed(messageId);
      await log(`✅ Отправлено в Telegram: message.id=${messageId}`);
    }

    // Сохранение в файл
    const safeTitle = sanitizeFilename(result.chat_title || 'unknown');
    const ts = new Date(result.timestamp).toISOString().replace(/[:.]/g, '-');
    const outputPath = path.join(OUTPUT_DIR, `${ts}_${safeTitle}.json`);
    await fs.mkdir(OUTPUT_DIR, { recursive: true });
    await fs.writeFile(outputPath, JSON.stringify(result, null, 2), 'utf8');

  } catch (err) {
    await log(`❌ Ошибка обработки ${filePath}: ${err.message}`);
  }
}

// === Мониторинг директории ===
async function watchDirectory() {
  await log(`👀 Слежу за: ${INPUT_DIR}`);
  await fs.mkdir(INPUT_DIR, { recursive: true });

  while (!isShuttingDown) {
    try {
      const files = await fs.readdir(INPUT_DIR);
      const jsonFiles = files
        .filter(f => f.endsWith('.json'))
        .map(f => path.join(INPUT_DIR, f))
        .sort();

      if (jsonFiles.length > 0) {
        await log(`📥 Найдено файлов: ${jsonFiles.length}`);
        for (const file of jsonFiles) {
          if (isShuttingDown) break;
          await parseMessageFile(file);
        }
      }

      await new Promise(r => setTimeout(r, 5000));
    } catch (err) {
      await log(`⚠️ Ошибка мониторинга: ${err.message}`);
      await new Promise(r => setTimeout(r, 10000));
    }
  }
}

// === Инициализация Redis ===
async function initRedis() {
  try {
    redisClient = createClient({ socket: { host: REDIS_HOST, port: REDIS_PORT } });
    redisClient.on('error', err => log(`❌ Redis error: ${err.message}`));
    await redisClient.connect();
    await log('✅ Подключено к Redis');
  } catch (err) {
    await log(`⚠️ Не удалось подключиться к Redis: ${err.message}`);
  }
}

// === Graceful shutdown ===
async function shutdown() {
  if (isShuttingDown) return;
  isShuttingDown = true;
  await log('🛑 Завершение работы...');

  if (redisClient) {
    await redisClient.quit().catch(() => {});
  }

  process.exit(0);
}

process.on('SIGINT', shutdown);
process.on('SIGTERM', shutdown);

// === Запуск ===
await log('🚀 Запуск OXXYEN Parser v2.0 (ESM)');
await initRedis();
await watchDirectory();