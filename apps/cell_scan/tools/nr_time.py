#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Plan SIB24 reception, report NR targets, and inspect decoded NR broadcasts."""
import argparse
from datetime import datetime, timedelta, timezone
import json
from pathlib import Path
import re

from pycrate_asn1dir import RRCNR

from possi import bcch_message, decode, find_field, read_logs, SIB1_LOG, SISCAN_LOG, time_count

NR_BCCH = RRCNR.NR_RRC_Definitions.BCCH_DL_SCH_Message
WINDOW_LOG = re.compile(r"\bsiwindow: khz=(\d+) pci=(\d+) bytes=(\d+) hex=([0-9a-f]+)", re.IGNORECASE)
SCAN_MIN_KHZ = 1840000
SCAN_MAX_KHZ = 2780000
NR_EPOCH = datetime(1900, 1, 1, tzinfo=timezone.utc)


def nr_arfcn_to_khz(arfcn):
    """3GPP TS 38.104 Table 5.4.2.1-1 global frequency raster."""
    if 0 <= arfcn < 600000:
        return 5 * arfcn
    if 600000 <= arfcn < 2016667:
        return 3000000 + 15 * (arfcn - 600000)
    if 2016667 <= arfcn <= 3279165:
        return 24250080 + 60 * (arfcn - 2016667)
    raise ValueError("NR-ARFCN outside the global raster")


def sib24_windows(payload, khz, pci, timeout_ms):
    kind, sib1 = bcch_message(payload)
    if kind != "systemInformationBlockType1":
        raise ValueError("expected LTE SIB1")
    eci, _ = sib1["cellAccessRelatedInfo"]["cellIdentity"]
    width = time_count(sib1["si-WindowLength"], "ms", {1, 2, 5, 10, 15, 20, 40})
    entries = [(x["si-Periodicity"], list(x["sib-MappingInfo"])) for x in sib1["schedulingInfoList"]]
    for i, more in enumerate(find_field(sib1, "schedulingInfoList-v12j0") or []):
        if i >= len(entries):
            raise ValueError("base and supplementary SI mappings have different lengths")
        entries[i][1].extend(more.get("sib-MappingInfo-v12j0", []))
    entries.extend((x["si-Periodicity-r12"], x["sib-MappingInfo-r12"])
                   for x in find_field(sib1, "schedulingInfoListExt-r12") or [])
    for i, (period, mapped) in enumerate(entries):
        if "sibType24-v1530" not in mapped and "sibType24" not in mapped:
            continue
        period_ms = 10 * time_count(period, "rf", {8, 16, 32, 64, 128, 256, 512})
        start = i * width
        if start + width > period_ms:
            raise ValueError("SIB24 window exceeds its period")
        yield {"khz": khz, "pci": pci, "entry": i, "period_ms": period_ms, "start_ms": start,
               "window_ms": width, "command": f"siwindow {khz} {pci} {eci} {period_ms} {start} {width} {timeout_ms}"}


def sib24_carriers(payload):
    kind, si = bcch_message(payload)
    if kind != "systemInformation":
        raise ValueError("expected LTE SystemInformation")
    extension, contents = si["criticalExtensions"]
    if extension != "systemInformation-r8":
        raise ValueError("expected ordinary LTE SystemInformation")
    for name, sib in contents["sib-TypeAndInfo"]:
        if name != "sib24-v1530":
            continue
        for carrier in sib.get("carrierFreqListNR-r15", []):
            arfcn = carrier["carrierFreq-r15"]
            khz = nr_arfcn_to_khz(arfcn)
            yield {"nr_arfcn": arfcn, "ssb_khz": khz,
                   "ssb_spacing": carrier.get("subcarrierSpacingSSB-r15"),
                   "bands": carrier.get("multiBandInfoList-r15", []),
                   "in_nomodem_scan_range": SCAN_MIN_KHZ <= khz <= SCAN_MAX_KHZ}


def inspect_nr(payload):
    branch, contents = decode(NR_BCCH, payload)["message"]
    if branch != "c1":
        raise ValueError("expected NR BCCH-DL-SCH c1")
    kind, message = contents
    if kind == "systemInformationBlockType1":
        for i, entry in enumerate(message.get("si-SchedulingInfo", {}).get("schedulingInfoList", [])):
            if any(sib["type"] == "sibType9" for sib in entry["sib-MappingInfo"]):
                yield {"sib9_schedule_index": i, "broadcast_status": entry["si-BroadcastStatus"],
                       "period": entry["si-Periodicity"]}
    elif kind == "systemInformation":
        critical, fields = message["criticalExtensions"]
        if critical != "systemInformation":
            raise ValueError("unsupported NR SystemInformation extension")
        for sib_type, sib in fields["sib-TypeAndInfo"]:
            if sib_type != "sib9":
                continue
            info = sib.get("timeInfo")
            if info is None:
                yield {"sib9": "no timeInfo"}
            else:
                utc = NR_EPOCH + timedelta(milliseconds=10 * info["timeInfoUTC"])
                yield {"sib9": "timeInfo", "utc_at_si_window_boundary": utc.isoformat()}
    else:
        raise ValueError("expected NR SIB1 or SystemInformation")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    plan = commands.add_parser("plan", help="plan SIB24 reception from full LTE SIB1 logs")
    plan.add_argument("logs", type=Path, nargs="+")
    plan.add_argument("--timeout-ms", type=int, default=20000)
    lte = commands.add_parser("carriers", help="decode advertised NR targets from siwindow logs")
    lte.add_argument("logs", type=Path, nargs="+")
    nr = commands.add_parser("nr-bcch", help="inspect a CRC-checked NR BCCH payload in hex")
    nr.add_argument("hex")
    args = parser.parse_args()

    try:
        if args.command == "nr-bcch":
            results = list(inspect_nr(bytes.fromhex(args.hex)))
            print(json.dumps(results))
        elif args.command == "plan":
            if not 1 <= args.timeout_ms <= 120000:
                parser.error("timeout must be between 1 and 120000 milliseconds")
            for khz, pci, payload in read_logs(args.logs, SIB1_LOG, SISCAN_LOG):
                for row in sib24_windows(payload, khz, pci, args.timeout_ms):
                    print(json.dumps(row))
        else:
            for khz, pci, payload in read_logs(args.logs, WINDOW_LOG):
                print(json.dumps({"lte_khz": khz, "lte_pci": pci, "nr_carriers": list(sib24_carriers(payload))}))
    except (ValueError, KeyError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
