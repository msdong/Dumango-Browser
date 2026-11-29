#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# Turns the Certificate Transparency log list that Chrome uses into the configuration OpenSSL reads, for
# Base/res/ladybird/CTLogList.cnf:
#   curl -o log_list.json https://www.gstatic.com/ct/log_list/v3/log_list.json
#   Meta/generate-ct-log-list.py log_list.json > Base/res/ladybird/CTLogList.cnf
# The browser checks certificates against the list for 70 days after its timestamp, as Chrome does.

import argparse
import json


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("log_list")
    log_list = json.load(open(parser.parse_args().log_list))

    logs = []
    for operator in log_list["operators"]:
        for log in operator.get("logs", []) + operator.get("tiled_logs", []):
            state = next(iter(log.get("state", {})), None)
            # NB: A pending or rejected log never counted; a retired one counted for what it logged before.
            if state in ("usable", "qualified", "readonly", "retired"):
                logs.append((operator["name"], log))

    print(f"# log_list_timestamp: {log_list['log_list_timestamp']}")
    print(f"enabled_logs = {','.join(f'log{index}' for index in range(len(logs)))}")
    for index, (operator, log) in enumerate(logs):
        print(f"\n[log{index}]")
        print(f"description = {operator}: {log['description']}")
        print(f"key = {log['key']}")


if __name__ == "__main__":
    main()
