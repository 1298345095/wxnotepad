"""Shared original selection setup and history capture for transliteration."""


def prepare_selection(original, sample, shape):
    data = sample.encode()
    original.reset(data, len(data) if shape == "reverse" else 0, 0 if shape in ("reverse", "empty") else len(data))
    if shape == "multiple":
        original.send(2563, 1)
        first = len(sample[0].encode())
        last = len(data) - len(sample[-1].encode())
        original.send(2572, first, 0)  # SetSelection(caret, anchor).
        original.send(2573, last, len(data))
    elif shape == "rectangle":
        original.send(2422, 1)
        original.send(2590, 0)  # SetRectangularSelectionAnchor.
        original.send(2588, len(data))  # SetRectangularSelectionCaret.
    original.send(2282, 1, original.put(b"!"))
    original.send(2176)
    if shape == "readonly":
        original.send(2171, 1)


def capture_command_history(original, command):
    original.command(command)
    after = original.state()
    selections = [(original.send(2579, n), original.send(2577, n)) for n in range(after["selections"])]
    original.send(2171, 0)
    if after["undo"]:
        original.send(2176)
    undo = original.state()
    if undo["redo"]:
        original.send(2011)
    redo = original.state()
    return dict(after=after, selections=selections, undo=undo, redo=redo)
