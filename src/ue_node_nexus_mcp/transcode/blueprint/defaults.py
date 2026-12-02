"""One semantic channel for locally declared Blueprint variable defaults."""

from copy import deepcopy

from ..errors import SyncError
from ..text.model import Prop


def normalize_member_defaults(document):
    defaults = document.find_sections("defaults")
    if not defaults:
        return document
    if len(defaults) > 1:
        raise SyncError("duplicate_section", "[defaults]", dict(line=defaults[1].line))
    own = {decl.id.casefold() for section in document.find_sections("variables") for decl in section.decls()}
    section = defaults[0]
    moved = [prop for prop in section.props() if prop.key.casefold() in own]
    if not moved and section.entries:
        return document
    names = [prop.key.casefold() for prop in moved]
    if len(names) != len(set(names)):
        raise SyncError("duplicate_property", "[defaults]", dict(line=section.line))
    normalized = deepcopy(document)
    variables = {decl.id.casefold(): decl for section in normalized.find_sections("variables") for decl in section.decls()}
    section = normalized.section("defaults")
    for prop in section.props():
        if prop.key.casefold() in variables:
            # A default block follows the declaration in the apply contract.
            variables[prop.key.casefold()].default = prop.value
    section.entries = [entry for entry in section.entries
                       if not isinstance(entry, Prop) or entry.key.casefold() not in variables]
    if not section.entries:
        normalized.sections.remove(section)
    return normalized
