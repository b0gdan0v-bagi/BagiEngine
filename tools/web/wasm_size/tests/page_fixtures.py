"""The page helpers that the tests of more than one module share: a sample tree, the page as a parser reads it, the tree back out of it."""

import json
from html.parser import HTMLParser

from wasm_tree import Node


class ScriptReader(HTMLParser):
    """The page as a browser's parser sees it: the text of each `<script>` by id (or by order when it has none), and the ids."""

    def __init__(self):
        super().__init__(convert_charrefs=False)
        self.scripts = []
        self.ids = set()
        self.titles = []
        self._script = None
        self._in_title = False

    def handle_starttag(self, tag, attrs):
        attributes = dict(attrs)
        if "id" in attributes:
            self.ids.add(attributes["id"])
        if tag == "script":
            self._script = [attributes.get("id"), ""]
            self.scripts.append(self._script)
        elif tag == "title":
            self._in_title = True
            self.titles.append("")

    def handle_endtag(self, tag):
        if tag == "script":
            self._script = None
        elif tag == "title":
            self._in_title = False

    def handle_data(self, data):
        if self._script is not None:
            self._script[1] += data
        elif self._in_title:
            self.titles[-1] += data


def read_page(page):
    reader = ScriptReader()
    reader.feed(page)
    reader.close()
    return reader


def sample_tree(names=()):
    tree = Node("game.wasm")
    tree.add(["code", "ns", "Foo"], 300, 1)
    tree.add(["code", "ns", "Foo"], 20, 1)
    tree.add(["code", "ns"], 5, 1)
    tree.add(["data"], 700)
    tree.add(["(headers)"], 12)
    for index, name in enumerate(names):
        tree.add(["code", name], 10 + index, 1)
    return tree


def embedded_tree(page):
    data = dict((id_, text) for id_, text in read_page(page).scripts)["report-data"]
    return Node.from_json(json.loads(data))


def embedded_document(page):
    """The JSON document of the page, as the script reads it (a tree or a diff)."""
    return json.loads(dict((id_, text) for id_, text in read_page(page).scripts)["report-data"])
