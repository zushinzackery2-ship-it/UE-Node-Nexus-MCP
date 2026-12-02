"""Indexed record metadata keeps observers independent of historical payload size."""

from __future__ import annotations

import json

from ...storage.io import canonical

FIELDS = ("workspace_id", "job_id", "operation", "status", "phase", "asset", "source", "candidate", "target",
          "result_commit", "agent_id", "head", "index", "base", "branch", "sparse", "closed", "schema_key")
DDL = """
CREATE TABLE IF NOT EXISTS record_metadata
    (category TEXT NOT NULL, id TEXT NOT NULL, workspace_id TEXT NOT NULL,
     status TEXT NOT NULL, phase TEXT NOT NULL, job_id TEXT NOT NULL DEFAULT '', summary TEXT NOT NULL,
     PRIMARY KEY(category, id),
     FOREIGN KEY(category, id) REFERENCES records(category, id) ON DELETE CASCADE);
CREATE INDEX IF NOT EXISTS record_metadata_workspace ON record_metadata(category, workspace_id, status, phase);
CREATE INDEX IF NOT EXISTS record_metadata_status ON record_metadata(category, status);
CREATE INDEX IF NOT EXISTS record_metadata_phase ON record_metadata(category, phase);
CREATE INDEX IF NOT EXISTS record_metadata_job ON record_metadata(category, job_id, phase);
"""


def migration_sql(version: int = 1) -> str:
    if version == 2:
        return ("ALTER TABLE record_metadata ADD COLUMN job_id TEXT NOT NULL DEFAULT '';\n"
                "UPDATE record_metadata SET job_id=COALESCE((SELECT json_extract(payload, '$.job_id') "
                "FROM records WHERE records.category=record_metadata.category AND records.id=record_metadata.id), '');\n"
                "UPDATE record_metadata SET summary=json_set(summary, '$.job_id', NULLIF(job_id, ''));\n")
    fields = ", ".join(f"'{name}', json_extract(payload, '$.{name}')" for name in FIELDS)
    summary = f"json_object({fields}, 'conflict_count', COALESCE(json_array_length(payload, '$.conflicts'), 0), "
    summary += "'file_count', (SELECT count(*) FROM json_each(records.payload, '$.files')))"
    return ("INSERT OR REPLACE INTO record_metadata (category, id, workspace_id, status, phase, job_id, summary) "
            "SELECT category, id, COALESCE(json_extract(payload, '$.workspace_id'), ''), "
            "COALESCE(json_extract(payload, '$.status'), ''), COALESCE(json_extract(payload, '$.phase'), ''), "
            "COALESCE(json_extract(payload, '$.job_id'), ''), "
            + summary + " FROM records;\n")


def metadata(payload: dict) -> dict:
    result = dict((name, payload[name]) for name in FIELDS if name in payload)
    result.update(conflict_count=len(payload.get("conflicts") or ()), file_count=len(payload.get("files") or ()))
    return result


def put(connection, category: str, identifier: str, payload: dict) -> None:
    connection.execute("INSERT INTO record_metadata (category, id, workspace_id, status, phase, job_id, summary) "
                       "VALUES (?, ?, ?, ?, ?, ?, ?) "
                       "ON CONFLICT(category,id) DO UPDATE SET workspace_id=excluded.workspace_id, "
                       "status=excluded.status, phase=excluded.phase, job_id=excluded.job_id, summary=excluded.summary",
                       (category, identifier, payload.get("workspace_id") or "", payload.get("status") or "",
                        payload.get("phase") or "", payload.get("job_id") or "", canonical(metadata(payload)).decode()))


def query(connection, category: str, *, workspace_id=None, job_id=None, exclude_status=(), exclude_phase=(), summary=False) -> list[dict]:
    conditions, parameters = ["r.category=?"], [category]
    for field, value in (("workspace_id", workspace_id), ("job_id", job_id)):
        if value is not None:
            conditions.append(f"m.{field}=?")
            parameters.append(value)
    for field, excluded in (("status", exclude_status), ("phase", exclude_phase)):
        if excluded:
            conditions.append(f"m.{field} NOT IN ({','.join('?' for _ in excluded)})")
            parameters.extend(excluded)
    projection = "m.summary" if summary else "r.payload"
    sql = f"SELECT r.id, {projection}, r.generation FROM records r "
    sql += "JOIN record_metadata m ON m.category=r.category AND m.id=r.id WHERE "
    sql += " AND ".join(conditions) + " ORDER BY r.updated, r.id"
    return [dict(json.loads(row[1]), id=row[0], generation=row[2]) for row in connection.execute(sql, parameters)]
