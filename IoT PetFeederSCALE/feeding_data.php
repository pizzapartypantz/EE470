<?php
declare(strict_types=1);
header('Content-Type: application/json; charset=utf-8');
require_once dirname(__DIR__) . '/config.php';

try {
    $pdo = new PDO("mysql:host=$host;dbname=$dbname;charset=utf8mb4", $username, $password, [
        PDO::ATTR_ERRMODE => PDO::ERRMODE_EXCEPTION,
        PDO::ATTR_DEFAULT_FETCH_MODE => PDO::FETCH_ASSOC
    ]);

    $events = $pdo->query(
        'SELECT event_id, recorded_at, duration_s, ATE_g, code
         FROM FeedingEvents ORDER BY recorded_at ASC'
    )->fetchAll();

    $stats = $pdo->query(
        "SELECT
            COALESCE(SUM(CASE WHEN code = 1 AND DATE(recorded_at) = CURDATE() THEN ATE_g ELSE 0 END), 0) AS today_consumption,
            COALESCE(SUM(CASE WHEN code = 1 AND DATE(recorded_at) = CURDATE() THEN duration_s ELSE 0 END), 0) AS today_duration,
            COALESCE(SUM(CASE WHEN code = 1 AND recorded_at >= CURDATE() - INTERVAL 6 DAY THEN ATE_g ELSE 0 END), 0) AS seven_day_consumption,
            COALESCE(SUM(CASE WHEN code = 1 AND recorded_at >= CURDATE() - INTERVAL 6 DAY THEN duration_s ELSE 0 END), 0) AS seven_day_duration
         FROM FeedingEvents"
    )->fetch();

    $todayDuration = (float)$stats['today_duration'];
    $sevenDayDuration = (float)$stats['seven_day_duration'];
    $response = [
        'events' => array_map(static function (array $row): array {
            return [
                'event_id' => (int)$row['event_id'],
                'recorded_at' => $row['recorded_at'],
                'duration_s' => (int)$row['duration_s'],
                'ATE_g' => (float)$row['ATE_g'],
                'code' => (int)$row['code']
            ];
        }, $events),
        'stats' => [
            'today_consumption_g' => (float)$stats['today_consumption'],
            'today_speed_g_sec' => $todayDuration > 0 ? (float)$stats['today_consumption'] / $todayDuration : 0,
            'average_daily_7d_g' => (float)$stats['seven_day_consumption'] / 7,
            'average_speed_7d_g_sec' => $sevenDayDuration > 0 ? (float)$stats['seven_day_consumption'] / $sevenDayDuration : 0
        ]
    ];
    echo json_encode($response);
} catch (Throwable $e) {
    error_log($e->getMessage());
    http_response_code(500);
    echo json_encode(['error' => 'database unavailable']);
}
?>
