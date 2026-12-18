FROM node:22-alpine AS frontend
WORKDIR /ui
COPY dashboard/frontend/package.json dashboard/frontend/package-lock.json ./
RUN npm ci --no-audit --no-fund
COPY dashboard/frontend/ ./
RUN npm run build

FROM python:3.11-slim
ENV PYTHONDONTWRITEBYTECODE=1 PYTHONUNBUFFERED=1
WORKDIR /app
COPY dashboard/requirements.txt ./
RUN pip install --no-cache-dir -r requirements.txt
COPY dashboard/app ./app
COPY dashboard/create_operator.py ./
COPY cloud_ems_python/ems_24h_log.csv /app/simulation/ems_24h_log.csv
COPY --from=frontend /ui/dist /app/frontend/dist
RUN mkdir -p /app/runtime && chown -R 10001:10001 /app/runtime
USER 10001:10001
EXPOSE 8000
CMD ["uvicorn", "app.main:app", "--host", "0.0.0.0", "--port", "8000", "--workers", "1"]
