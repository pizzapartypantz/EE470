<?php
declare(strict_types=1);
header('Content-Type: application/json; charset=utf-8');
require_once dirname(__DIR__) . '/config.php';

function reply(array $body, int $status = 200): void {
    http_response_code($status);
    echo json_encode($body);
    exit;
}

$duration = filter_input(INPUT_GET, 'duration', FILTER_VALIDATE_INT);
$ateRaw = $_GET['ate'] ?? null;
$code = filter_input(INPUT_GET, 'code', FILTER_VALIDATE_INT);

if ($duration === false || $duration === null || $ateRaw === null ||
    !is_numeric($ateRaw) || $code === false || $code === null) {
    reply(['ok' => false, 'error' => 'duration, ate, and code are required'], 400);
}

$ate = round((float)$ateRaw, 2);
if ($code === -1) {
    if ($duration !== -1 || $ate < 0) reply(['ok' => false, 'error' => 'invalid refill values'], 400);
} elseif ($code === 1) {
    if ($duration < 0 || $ate < 0) reply(['ok' => false, 'error' => 'invalid feeding values'], 400);
} else {
    reply(['ok' => false, 'error' => 'code must be -1 or 1'], 400);
}

try {
    $pdo = new PDO("mysql:host=$host;dbname=$dbname;charset=utf8mb4", $username, $password, [
        PDO::ATTR_ERRMODE => PDO::ERRMODE_EXCEPTION,
        PDO::ATTR_DEFAULT_FETCH_MODE => PDO::FETCH_ASSOC
    ]);

    // A retry arriving within 10 seconds with identical event values is treated
    // as the same event. The server timestamp remains authoritative.
    $duplicate = $pdo->prepare(
        'SELECT event_id FROM FeedingEvents
         WHERE duration_s = :duration AND ATE_g = :ate AND code = :code
         AND recorded_at >= (CURRENT_TIMESTAMP - INTERVAL 10 SECOND)
         ORDER BY event_id DESC LIMIT 1'
    );
    $duplicate->execute(['duration' => $duration, 'ate' => $ate, 'code' => $code]);
    $existing = $duplicate->fetch();
    if ($existing) reply(['ok' => true, 'duplicate' => true, 'event_id' => (int)$existing['event_id']]);

    $insert = $pdo->prepare(
        'INSERT INTO FeedingEvents (duration_s, ATE_g, code)
         VALUES (:duration, :ate, :code)'
    );
    $insert->execute(['duration' => $duration, 'ate' => $ate, 'code' => $code]);
    reply(['ok' => true, 'duplicate' => false, 'event_id' => (int)$pdo->lastInsertId()]);
} catch (Throwable $e) {
    error_log($e->getMessage());
    reply(['ok' => false, 'error' => 'database unavailable'], 500);
}
?>
