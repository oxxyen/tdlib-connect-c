// sender.mjs
import { createClient } from 'redis';
import { parse } from 'dotenv';
import fs from 'fs/promises';
import path from 'path';
import { fileURLToPath } from 'url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const envConfig = parse(await fs.readFile(path.join(__dirname, '.env')));

const BOT_TOKEN = envConfig.BOT_TOKEN;
const TARGET_CHANNEL = envConfig.TARGET_CHANNEL;
const REDIS_HOST = envConfig.REDIS_HOST || '127.0.0.1';
const REDIS_PORT = parseInt(envConfig.REDIS_PORT) || 6379;

const LOG_FILE = path.join(__dirname, 'sender.log');

async function log(msg) {
  const line = `[${new Date().toISOString()}] ${msg}\n`;
  await fs.appendFile(LOG_FILE, line, 'utf8');
  console.log(line.trim());
}

async function sendToTelegram(text) {
  if (!BOT_TOKEN || !TARGET_CHANNEL) {
    await log('⚠️ Пропущена отправка: нет токена или канала');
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
    const data = await res.json();
    if (!data.ok) throw new Error(data.description || 'API error');
    return true;
  } catch (err) {
    await log(`❌ Telegram: ${err.message}`);
    return false;
  }
}

function formatMessage(data) {
  const date = new Date(data.timestamp * 1000).toLocaleString('ru-RU', {
    day: '2-digit',
    month: '2-digit',
    year: 'numeric',
    hour: '2-digit',
    minute: '2-digit'
  });

  let text = ``;
  if (data.url) {
    text += `\n🔗 ${data.url}\n`;
  }
  if (data.text) {
    text += `\n${data.text}\n`;
  }
  text += `\n— <i>OXXYEN STORAGE</i>`;
  return text;
}

let redisClient;

async function startConsumer() {
  redisClient = createClient({ socket: { host: REDIS_HOST, port: REDIS_PORT } });
  redisClient.on('error', err => log(`❌ Redis: ${err.message}`));
  await redisClient.connect();

  await log('✅ Подключено к Redis. Ожидаю сообщения из queue:messages...');

  while (true) {
    try {
      // Блокирующее ожидание сообщения
      const result = await redisClient.brPop('queue:messages', 0);
      if (result?.element) {
        const jsonStr = result.element;
        const data = JSON.parse(jsonStr);

        const formatted = formatMessage(data);
        const sent = await sendToTelegram(formatted);
        if (sent) {
          await log(`✅ Отправлено: ${data.chat_title || 'unknown'}`);
        }
      }
    } catch (err) {
      await log(`💥 Ошибка обработки: ${err.message}`);
      await new Promise(r => setTimeout(r, 2000));
    }
  }
}

async function shutdown() {
  await log('🛑 Завершение отправки...');
  if (redisClient) await redisClient.quit().catch(() => {});
  process.exit(0);
}

process.on('SIGINT', shutdown);
process.on('SIGTERM', shutdown);

// Запуск
await log('🚀 Запуск OXXYEN Telegram Sender (Redis → Telegram)');
await startConsumer();