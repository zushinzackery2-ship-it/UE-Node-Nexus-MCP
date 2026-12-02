"""Use the same candidate interfaces during capture, lint, merge and planning."""

from contextlib import contextmanager

from .blueprint import interfaces as blueprint
from .material import interfaces as material


@contextmanager
def documents(items):
    candidates = list(items)
    with material.documents(candidates), blueprint.documents(candidates):
        yield


@contextmanager
def catalogs(material_records, blueprint_records):
    with material.use(material_records), blueprint.use(blueprint_records):
        yield


def fingerprint():
    return material.fingerprint() + blueprint.fingerprint()
