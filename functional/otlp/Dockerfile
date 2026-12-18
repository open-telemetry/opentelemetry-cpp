# Copyright The OpenTelemetry Authors
# SPDX-License-Identifier: Apache-2.0

FROM otel/opentelemetry-collector:0.167.0@sha256:4e6a5d8e111742d109ac5fa11a4b6d92669d5717c161b571e39858bc71df0353
COPY . .
CMD ["--config", "/otel-cpp/otel-config.yaml"]
EXPOSE 4317
EXPOSE 4318
