# Shared by standalone adventures, level saves and Game Flow checkpoints.
import json
import os


def _remove_slot(path):
    try:
        os.remove(path)
    except OSError as error:
        if not error.args or error.args[0] != 2:  # ENOENT on MicroPython and desktop
            raise


def _delete_save(path):
    # A backup is readable when the live file is absent. Remove it first.
    _remove_slot(path+".bak")
    _remove_slot(path+".tmp")
    _remove_slot(path)


def _write_save(path, data):
    value = json.dumps(data, separators=(",", ":")).encode()
    if len(value) > 65536:
        raise ValueError("Save too large")
    temp, backup = path+".tmp", path+".bak"
    try:
        with open(temp, "wb") as file:
            if file.write(value) != len(value):
                raise OSError("Incomplete save")
        # FAT cannot replace an existing file. After an interrupted rotation
        # the backup may be the only copy, so rotate only a present live slot.
        try:
            os.stat(path)
        except OSError as error:
            if not error.args or error.args[0] != 2:
                raise
            live = False
        else:
            live = True
            _remove_slot(backup)
            os.rename(path, backup)
        try:
            os.rename(temp, path)
        except OSError:
            if live:
                os.rename(backup, path)
            raise
    except:
        _remove_slot(temp)
        raise
    _remove_slot(backup)


def _read_save(path):
    try:
        file = open(path, "rb")
    except OSError as error:
        if not error.args or error.args[0] != 2:
            raise
        file = open(path+".bak", "rb")
    with file:
        # Avoid allocating the full slot limit for small games.
        file.seek(0, 2)
        if file.tell() > 65536:
            raise ValueError("Save too large")
        file.seek(0)
        return json.load(file)
