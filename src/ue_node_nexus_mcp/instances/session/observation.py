"""Merge observations without reversing a Guard epoch within one process lifetime."""

import logging

LOG = logging.getLogger(__name__)


def merge_observation(known: dict, incoming: dict) -> dict:
    result = dict(incoming)
    if not known.get("instance_id") or known.get("instance_id") != incoming.get("instance_id"):
        return result
    epoch, observed = known.get("context_epoch"), incoming.get("context_epoch")
    if epoch is not None and (observed is None or observed < epoch):
        result["context_epoch"] = epoch
        LOG.debug("context_epoch_retained instance=%s known=%s observed=%s",
                  known["instance_id"], epoch, observed)
    return result
