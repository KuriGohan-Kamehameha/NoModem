#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Plan and decode public LTE positioning SI from the ESP-IDF console."""
import argparse
from datetime import datetime, timedelta, timezone
import json
from pathlib import Path
import re

from pycrate_asn1dir import LPP, RRCLTE

BCCH = RRCLTE.EUTRA_RRC_Definitions.BCCH_DL_SCH_Message
ASSISTANCE = LPP.LPP_Broadcast_Definitions.AssistanceDataSIBelement_r15
REFERENCE_TIME = LPP.LPP_PDU_Definitions.GNSS_ReferenceTime
REFERENCE_LOCATION = LPP.LPP_PDU_Definitions.GNSS_ReferenceLocation
UTC_MODEL = LPP.LPP_PDU_Definitions.GNSS_UTC_Model
OTDOA = LPP.LPP_Broadcast_Definitions.OTDOA_UE_Assisted_r15
GPS_EPOCH = datetime(1980, 1, 6, tzinfo=timezone.utc)
SUPPORTED_TYPES = {"posSibType1-1", "posSibType1-2", "posSibType2-8", "posSibType3-1"}
SIB1_LOG = re.compile(r"\bsi: khz=(\d+) pci=(\d+) entry=32 bytes=(\d+) hex=([0-9a-f]+)", re.IGNORECASE)
SISCAN_LOG = re.compile(
    r"\bsiscan: khz=(\d+) pci=(\d+) entry=32 bytes=(\d+)\r?\n((?:[0-9a-f]+\r?\n)+)", re.IGNORECASE
)
POS_LOG = re.compile(r"\bpos: khz=(\d+) pci=(\d+) bytes=(\d+) hex=([0-9a-f]+)", re.IGNORECASE)


def find_field(data, name):
    """Follow decoded RRC extension chains, including CONTAINING open types."""
    if isinstance(data, dict):
        if name in data:
            return data[name]
        for value in data.values():
            found = find_field(value, name)
            if found is not None:
                return found
    elif isinstance(data, (tuple, list)):
        for value in data:
            found = find_field(value, name)
            if found is not None:
                return found
    return None


def decode(schema, payload):
    schema.from_uper(payload)
    return schema.get_val()


def bcch_message(payload):
    branch, message = decode(BCCH, payload)["message"]
    if branch != "c1":
        raise ValueError("unsupported BCCH message class")
    return message


def time_count(value, prefix, allowed):
    match = re.fullmatch(re.escape(prefix) + r"([0-9]+)", value)
    if not match or int(match[1]) not in allowed:
        raise ValueError(f"invalid {prefix} interval {value}")
    return int(match[1])


def plan_windows(payload, khz, pci, timeout_ms):
    kind, sib1 = bcch_message(payload)
    if kind != "systemInformationBlockType1":
        raise ValueError("expected SIB1")
    cell_id, _ = sib1["cellAccessRelatedInfo"]["cellIdentity"]
    positioning = find_field(sib1, "posSchedulingInfoList-r15") or []
    normal = [item["si-Periodicity"] for item in sib1["schedulingInfoList"]]
    normal.extend(item["si-Periodicity-r12"]
                  for item in find_field(sib1, "schedulingInfoListExt-r12") or [])
    width = time_count(sib1["si-WindowLength"], "ms", {1, 2, 5, 10, 15, 20, 40})
    has_offset = find_field(sib1, "si-posOffset-r15") == "true"
    base = sum(p == "rf8" for p in normal) if has_offset else len(normal)
    windows = []
    for index, window in enumerate(positioning):
        period = 10 * time_count(window["posSI-Periodicity-r15"], "rf", {8, 16, 32, 64, 128, 256, 512})
        start = (base + index) * width + (80 if has_offset else 0)
        if start + width > period:
            raise ValueError(f"positioning window {index} exceeds its period")
        mapping = window["posSIB-MappingInfo-r15"]
        clear = [e["posSibType-r15"] for e in mapping if "encrypted-r15" not in e]
        protected = [e["posSibType-r15"] for e in mapping if "encrypted-r15" in e]
        # A co-scheduled protected copy is ambiguous in raw SI output. Do not
        # use this window for that type when its only clear member is ambiguous.
        candidates = SUPPORTED_TYPES.intersection(clear).difference(protected)
        command = f"pos {khz} {pci} {cell_id} {period} {start} {width} {timeout_ms}" if candidates else None
        windows.append({"index": index, "period_ms": period, "start_ms": start, "window_ms": width,
                        "clear": clear, "protected": protected, "command": command})
    return {"khz": khz, "pci": pci, "cell_id": cell_id, "positioning_windows": windows}


def lte_time_relations(reference):
    relations = []
    for cell in reference.get("gnss-ReferenceTimeForCells", []):
        network = cell["networkTime"]
        rat, identity = network["cellID"]
        if rat != "eUTRA":
            continue
        phase = (network["secondsFromFrameStructureStart"] * 1_000_000_000 +
                 network["fractionalSecondsFromFrameStructureStart"] * 250)
        if phase >= 10_240_000_000:
            raise ValueError("LTE reference phase is outside the SFN cycle")
        relations.append({"pci": identity["physCellId"], "earfcn": identity["earfcn"],
                          "sfn_cycle_phase_ns": phase,
                          "time_uncertainty_code": cell.get("referenceTimeUnc"),
                          "frame_drift_code": network.get("frameDrift")})
    return relations


def decode_assistance(kind, container, gps_utc_offset):
    envelope = decode(ASSISTANCE, container)
    result = {"type": kind}
    if "expirationTime-r15" in envelope:
        result["expiration"] = envelope["expirationTime-r15"]
    if "cipheringKeyData-r15" in envelope:
        result["status"] = "protected"
        return result
    if "segmentationInfo-r15" in envelope:
        result["status"] = "segmented"
        return result
    payload = envelope["assistanceDataElement-r15"]
    if kind == "posSib1-1-r15":
        time = decode(REFERENCE_TIME, payload)
        system = time["gnss-SystemTime"]
        gnss = system["gnss-TimeID"]["gnss-id"]
        day = system["gnss-DayNumber"]
        seconds = system["gnss-TimeOfDay"]
        millis = system.get("gnss-TimeOfDayFrac-msec", 0)
        result.update(gnss=gnss, day=day, seconds=seconds, milliseconds=millis,
                      lte_time_relations=lte_time_relations(time))
        if gps_utc_offset is not None and gnss == "gps":
            stamp = GPS_EPOCH + timedelta(days=day, seconds=seconds - gps_utc_offset, milliseconds=millis)
            result["utc_reference"] = stamp.isoformat()
    elif kind == "posSib2-8-r15":
        model, values = decode(UTC_MODEL, payload)
        result["utc_model"] = model
        if model == "utcModel1":
            result["leap_seconds"] = values["gnss-Utc-DeltaTls"]
    elif kind == "posSib1-2-r15":
        result["prior_location"] = decode(REFERENCE_LOCATION, payload)["threeDlocation"]
    elif kind == "posSib3-1-r15":
        result["otdoa_frequency_layers"] = len(decode(OTDOA, payload)["otdoa-NeighbourCellInfoList-r15"])
    else:
        result["status"] = "unexamined"
    return result


def decode_positioning(payload, gps_utc_offset=None):
    kind, si = bcch_message(payload)
    if kind != "systemInformation":
        raise ValueError("expected SystemInformation")
    extension, message = si["criticalExtensions"]
    if extension != "criticalExtensionsFuture-r15" or message[0] != "posSystemInformation-r15":
        raise ValueError("expected positioning SystemInformation")
    positioning = message[1]
    return [decode_assistance(kind, info["assistanceDataSIB-Element-r15"], gps_utc_offset)
            for kind, info in positioning["posSIB-TypeAndInfo-r15"]
            if kind in {"posSib1-1-r15", "posSib1-2-r15", "posSib2-8-r15", "posSib3-1-r15"}]


def read_logs(paths, *patterns):
    for path in paths:
        log = path.read_text(errors="replace")
        for pattern in patterns:
            for khz, pci, length, encoded in pattern.findall(log):
                payload = bytes.fromhex(encoded)
                if len(payload) != int(length):
                    raise ValueError(f"{path}: incomplete payload at {khz} kHz")
                yield int(khz), int(pci), payload


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    plan = commands.add_parser("plan", help="read full SIB1 console captures and plan clear positioning windows")
    plan.add_argument("logs", nargs="+", type=Path)
    plan.add_argument("--timeout-ms", type=int, default=120000)
    inspect = commands.add_parser("decode", help="decode positioning SI console captures")
    inspect.add_argument("logs", nargs="+", type=Path)
    inspect.add_argument("--gps-utc-offset", type=int, help="a verified GPS-minus-UTC offset in seconds")
    args = parser.parse_args()
    if args.command == "plan":
        if not 1 <= args.timeout_ms <= 120000:
            parser.error("timeout must be between 1 and 120000 milliseconds")
        records = read_logs(args.logs, SIB1_LOG, SISCAN_LOG)
    else:
        records = read_logs(args.logs, POS_LOG)
    try:
        count = 0
        for khz, pci, payload in records:
            if args.command == "plan":
                result = plan_windows(payload, khz, pci, args.timeout_ms)
            else:
                result = {"khz": khz, "pci": pci,
                          "assistance": decode_positioning(payload, args.gps_utc_offset)}
            print(json.dumps(result))
            count += 1
        if not count:
            parser.error("no matching complete console captures")
    except (ValueError, KeyError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
