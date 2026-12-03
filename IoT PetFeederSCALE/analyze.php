<?php
declare(strict_types=1);
header('Content-Type: application/json; charset=utf-8');
require_once dirname(__DIR__) . '/config.php';

// Add these two variables to your existing config.php:
// $gemini_api_key = 'YOUR_GEMINI_API_KEY';
// $gemini_model = 'gemini-2.5-flash';
$gemini_api_key = $gemini_api_key ?? '';
$gemini_model = $gemini_model ?? 'gemini-3.5-flash-lite';

try {
    if ($gemini_api_key === '') throw new RuntimeException('Gemini API key is not configured.');
    $pdo = new PDO("mysql:host=$host;dbname=$dbname;charset=utf8mb4", $username, $password, [
        PDO::ATTR_ERRMODE => PDO::ERRMODE_EXCEPTION,
        PDO::ATTR_DEFAULT_FETCH_MODE => PDO::FETCH_ASSOC
    ]);
    $rows = $pdo->query(
        'SELECT recorded_at, duration_s, ATE_g
         FROM FeedingEvents WHERE code = 1
         ORDER BY recorded_at DESC LIMIT 20'
    )->fetchAll();
    if (count($rows) < 1) throw new RuntimeException('No feeding records are available yet.');

    $latest = $rows[0];
    $previous = array_slice($rows, 1);
    $avg = static function (array $items, string $key): float {
        if (!$items) return 0.0;
        return array_sum(array_map(static fn($r) => (float)$r[$key], $items)) / count($items);
    };
    $avgDuration = $avg($previous, 'duration_s');
    $avgFood = $avg($previous, 'ATE_g');
    $avgSpeed = 0.0;
    $speedCount = 0;
    foreach ($previous as $row) {
        if ((float)$row['duration_s'] > 0) { $avgSpeed += (float)$row['ATE_g'] / (float)$row['duration_s']; $speedCount++; }
    }
    $avgSpeed = $speedCount ? $avgSpeed / $speedCount : 0.0;
    $latestSpeed = (float)$latest['duration_s'] > 0 ? (float)$latest['ATE_g'] / (float)$latest['duration_s'] : 0.0;

    $prompt = "You are analyzing a pet feeding monitor. Compare the latest feeding event with the previous " . count($previous) . " valid events. Use simple language, identify whether it appears NORMAL or UNUSUAL, and explain meaningful differences. Do not diagnose a medical condition. Return 3-5 sentences and end with exactly 'Status: NORMAL' or 'Status: UNUSUAL'.\n\n" .
        json_encode([
            'latest' => ['duration_s' => (int)$latest['duration_s'], 'food_g' => (float)$latest['ATE_g'], 'speed_g_sec' => $latestSpeed],
            'previous_averages' => ['duration_s' => $avgDuration, 'food_g' => $avgFood, 'speed_g_sec' => $avgSpeed]
        ], JSON_PRETTY_PRINT);

    $url = 'https://generativelanguage.googleapis.com/v1beta/models/' . rawurlencode($gemini_model) . ':generateContent';
    $payload = json_encode([
        'contents' => [['role' => 'user', 'parts' => [['text' => $prompt]]]],
        'generationConfig' => ['temperature' => 0.2, 'maxOutputTokens' => 180]
    ]);
    $ch = curl_init($url);
    curl_setopt_array($ch, [
        CURLOPT_POST => true, CURLOPT_RETURNTRANSFER => true,
        CURLOPT_HTTPHEADER => ['Content-Type: application/json', 'x-goog-api-key: ' . $gemini_api_key],
        CURLOPT_POSTFIELDS => $payload, CURLOPT_TIMEOUT => 25
    ]);
    $raw = curl_exec($ch); $status = curl_getinfo($ch, CURLINFO_HTTP_CODE); curl_close($ch);
    $json = json_decode((string)$raw, true);
    $text = $json['candidates'][0]['content']['parts'][0]['text'] ?? null;
    if ($status < 200 || $status >= 300 || !$text) throw new RuntimeException('Gemini unavailable');
    echo json_encode(['ok' => true, 'analysis' => $text]);
} catch (Throwable $e) {
    http_response_code(200);
    echo json_encode(['ok' => false, 'message' => 'AI analysis is currently unavailable. Please try again.']);
}
?>
