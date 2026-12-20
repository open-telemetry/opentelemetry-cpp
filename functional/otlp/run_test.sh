#!/bin/bash

# Copyright The OpenTelemetry Authors
# SPDX-License-Identifier: Apache-2.0

set -e

# To run tests in a local dev environment:
# - make sure docker is running
# - set BUILD_DIR to the top level build directory,

[ -z "${BUILD_DIR}" ] && export BUILD_DIR="${HOME}/build"

export CERT_DIR=../cert

export TEST_BIN_DIR="${BUILD_DIR}/functional/otlp/"

# SELINUX
# https://docs.docker.com/storage/bind-mounts/#configure-the-selinux-label

USE_MOUNT_OPTION=""

if [ -x "$(command -v getenforce)" ]; then
  SELINUXSTATUS=$(getenforce);
  if [ "${SELINUXSTATUS}" == "Enforcing" ]; then
    echo "Detected SELINUX"
    USE_MOUNT_OPTION=":z"
  fi;
fi

#
# Prepare docker image
#

docker build -t otelcpp-func-test .

#
# Collector helpers
#

COLLECTOR_READY_TIMEOUT_SECONDS=60
CURRENT_CONTAINER=""

dump_collector_diagnostics() {
  local name="$1"
  local port="$2"
  echo "::group::Collector diagnostics (${name})"
  docker ps -a --filter "name=${name}" || true
  docker logs --tail 200 "${name}" 2>&1 || true
  if [ -n "${port}" ]; then
    docker port "${name}" || true
    (command -v ss > /dev/null && ss -ltnp | grep ":${port}") || true
    getent ahosts localhost || true
    for host in 127.0.0.1 ::1; do
      if timeout 2 bash -c "</dev/tcp/${host}/${port}" 2> /dev/null; then
        echo "${host}:${port} accepts connections"
      else
        echo "${host}:${port} refuses connections"
      fi
    done
  fi
  echo "::endgroup::"
}

on_exit() {
  local rc=$?
  if [ ${rc} -ne 0 ] && [ -n "${CURRENT_CONTAINER}" ]; then
    dump_collector_diagnostics "${CURRENT_CONTAINER}" ""
  fi
}

trap on_exit EXIT

# Usage: start_collector <container name> <port> [docker run options...]
# Waits until the collector accepts connections on localhost:<port>.
start_collector() {
  local name="$1"
  local port="$2"
  shift 2

  docker run -d --name "${name}" -p "${port}:${port}" "$@" otelcpp-func-test
  CURRENT_CONTAINER="${name}"

  local deadline=$((SECONDS + COLLECTOR_READY_TIMEOUT_SECONDS))
  while [ ${SECONDS} -lt ${deadline} ]; do
    if [ "$(docker inspect -f '{{.State.Running}}' "${name}" 2> /dev/null)" != "true" ]; then
      echo "::error::Collector container ${name} is not running"
      dump_collector_diagnostics "${name}" "${port}"
      exit 1
    fi
    if timeout 2 bash -c "</dev/tcp/localhost/${port}" 2> /dev/null; then
      echo "Collector ${name} is ready on localhost:${port}"
      return 0
    fi
    sleep 1
  done

  echo "::error::Collector ${name} is not reachable on localhost:${port} after ${COLLECTOR_READY_TIMEOUT_SECONDS}s"
  dump_collector_diagnostics "${name}" "${port}"
  exit 1
}

stop_collector() {
  local name="$1"
  docker stop "${name}"
  docker rm "${name}"
  CURRENT_CONTAINER=""
}

echo "REPORT:" > report.log

#
# Exercising HTTP functional tests
#

export TEST_EXECUTABLE="func_otlp_http"
export TEST_URL="localhost:4318/v1/traces"

#
# MODE 'NONE'
#

export SERVER_MODE="none"
./run_test_mode.sh

#
# MODE 'HTTP'
#

echo ""
echo "###############################################################"
echo "Starting otelcol --config otel-config-http.yaml"
echo "###############################################################"
echo ""

start_collector otelcpp-test-http 4318 \
  -v "$(pwd)/otel-docker-config-http.yaml:/otel-cpp/otel-config.yaml${USE_MOUNT_OPTION}"

export SERVER_MODE="http"
./run_test_mode.sh

echo ""
echo "###############################################################"
echo "Stopping otelcol (http)"
echo "###############################################################"
echo ""

stop_collector otelcpp-test-http

#
# MODE 'SSL'
#

echo ""
echo "###############################################################"
echo "Starting otelcol --config otel-config-https.yaml"
echo "###############################################################"
echo ""

start_collector otelcpp-test-https 4318 \
  -v "$(pwd)/otel-docker-config-https.yaml:/otel-cpp/otel-config.yaml${USE_MOUNT_OPTION}" \
  -v "$(pwd)/../cert/ca.pem:/otel-cpp/ca.pem${USE_MOUNT_OPTION}" \
  -v "$(pwd)/../cert/server_cert.pem:/otel-cpp/server_cert.pem${USE_MOUNT_OPTION}" \
  -v "$(pwd)/../cert/server_cert-key.pem:/otel-cpp/server_cert-key.pem${USE_MOUNT_OPTION}"

export SERVER_MODE="https"
./run_test_mode.sh

echo ""
echo "###############################################################"
echo "Stopping otelcol (https)"
echo "###############################################################"
echo ""

stop_collector otelcpp-test-https

#
# Exercising gRPC functional tests
#
export TEST_EXECUTABLE="func_otlp_grpc"
export TEST_URL="localhost:4317"

#
# MODE 'SSL'
#

echo ""
echo "###############################################################"
echo "Starting otelcol --config otel-config-https-mtls.yaml"
echo "###############################################################"
echo ""

start_collector otelcpp-test-grpc-mtls 4317 \
  -v "$(pwd)/otel-docker-config-https-mtls.yaml:/otel-cpp/otel-config.yaml${USE_MOUNT_OPTION}" \
  -v "$(pwd)/../cert/ca.pem:/otel-cpp/ca.pem${USE_MOUNT_OPTION}" \
  -v "$(pwd)/../cert/client_cert.pem:/otel-cpp/client_cert.pem${USE_MOUNT_OPTION}" \
  -v "$(pwd)/../cert/server_cert.pem:/otel-cpp/server_cert.pem${USE_MOUNT_OPTION}" \
  -v "$(pwd)/../cert/server_cert-key.pem:/otel-cpp/server_cert-key.pem${USE_MOUNT_OPTION}"

export SERVER_MODE="https"
./run_test_mode.sh

echo ""
echo "###############################################################"
echo "Stopping otelcol (https / mTLS)"
echo "###############################################################"
echo ""

stop_collector otelcpp-test-grpc-mtls

echo ""
echo "###############################################################"
echo "TEST REPORT"
echo "###############################################################"
echo ""

cat report.log

export PASSED_COUNT=`grep -c "PASSED" report.log`
export FAILED_COUNT=`grep -c "FAILED" report.log`

echo ""
echo "###############################################################"
echo "TEST VERDICT: ${PASSED_COUNT} PASSED, ${FAILED_COUNT} FAILED"
echo "###############################################################"
echo ""

if [ "${FAILED_COUNT}" != "0" ]; then
  #
  # CI FAILED
  #

  exit 1
fi;

#
# CI PASSED
#
exit 0
