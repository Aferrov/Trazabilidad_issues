#!/usr/bin/env bash
set -e

PORT="${PORT:-6080}"

cat > /etc/nginx/sites-enabled/default <<EOF
server {
    listen ${PORT} default_server;
    server_name _;

    location = / {
        proxy_pass http://127.0.0.1:8000;
    }

    location = /start {
        proxy_pass http://127.0.0.1:8000;
    }

    location ~ ^/ws/(61[0-1][0-9])$ {
        proxy_pass http://127.0.0.1:\$1;
        proxy_http_version 1.1;
        proxy_set_header Upgrade \$http_upgrade;
        proxy_set_header Connection "upgrade";
        proxy_read_timeout 3600s;
    }

    location / {
        root /usr/share/novnc;
        try_files \$uri \$uri/ =404;
    }
}
EOF

nginx
echo "[GourceTrace Web] Listo en http://localhost:${PORT}"
exec python3 /app/session_manager.py
