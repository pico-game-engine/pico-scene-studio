# Studio supplies the module name, extension, file and build hashes, and replacement approvals.
import os
import hashlib


def exists(path):
    try:
        os.stat(path)
        return True
    except OSError as error:
        if error.args[0] == 2:  # ENOENT on the SD filesystem
            return False
        raise


def checksum(path):
    digest = hashlib.sha256()
    with open(path, "rb") as source:
        while True:
            chunk = source.read(2048)
            if not chunk:
                break
            digest.update(chunk)
    return digest.digest().hex()


def sync():
    if hasattr(os, "sync"):
        os.sync()


def discard(path):
    if exists(path):
        os.remove(path)


def stage(remote, path, expected):
    print("STUDIO: Copying " + path)
    with open(remote, "rb") as source, open(path + ".studio-new", "wb") as dest:
        copied = 0
        while True:
            chunk = source.read(2048)
            if not chunk:
                break
            if dest.write(chunk) != len(chunk):
                raise OSError("Incomplete SD write")
            copied += len(chunk)
            if copied % 65536 == 0:
                print("STUDIO: Copied %d KiB." % (copied // 1024))
    sync()
    print("STUDIO: Verifying " + path)
    if checksum(path + ".studio-new") != expected:
        raise ValueError("The SD readback did not match the build. Retry the install.")


def identity(base):
    # Bind approval to both files, including a previous single-file export.
    ext = ""
    for suffix in (".py", ".mpy"):
        if exists(base + suffix):
            if ext:
                raise ValueError("Both .py and .mpy exist for " + base + ". Move one off the card.")
            ext = suffix
    module = checksum(base + ext) if ext else ""
    data = checksum(base + ".dat") if exists(base + ".dat") else ""
    if not ext and not data:
        return ""
    return hashlib.sha256((ext + module + data).encode()).digest().hex()


def retire_legacy(old, saved):
    if not exists(old):
        return
    if not LEGACY_APPROVED or checksum(old) != LEGACY_APPROVED or exists(saved):
        raise ValueError("The Apps copy changed. Check the SD card and retry.")
    os.rename(old, saved)
    try:
        sync()
    except BaseException:
        os.rename(saved, old)
        raise


def install(folder, old, saved):
    base = folder + "/" + APP_NAME
    target, data = base + EXT, base + ".dat"
    paths = (base + ".py", base + ".mpy", data)
    # Back up the module first and publish it last. A missing module means
    # a transfer was interrupted before the data and player were both live.
    if not exists(paths[0]) and not exists(paths[1]):
        # A first install or an upgrade from a single-file player has no
        # data backup. Recognize only our exact interrupted pair on retry.
        if (exists(data) and not exists(data + ".studio-old") and
                not exists(data + ".studio-new") and exists(target + ".studio-new") and
                checksum(data) == DATA_HASH and checksum(target + ".studio-new") == MODULE_HASH):
            os.rename(data, data + ".studio-new")
        for path in (data, paths[0], paths[1]):
            if exists(path + ".studio-old"):
                discard(path)
                os.rename(path + ".studio-old", path)
        sync()
    current = identity(base)
    if current == EXPECTED:
        retire_legacy(old, saved)
        for path in paths:
            discard(path + ".studio-new")
            discard(path + ".studio-old")
        return
    if current != APPROVED:
        if APPROVED:
            raise ValueError("The installed game changed. Check the SD card and retry.")
        return current
    for path in paths:
        if exists(path + ".studio-old"):
            raise ValueError("Keep the recovery copy safe. Move " + path + ".studio-old off the card and retry.")
    try:
        stage("/remote/game.bin", target, MODULE_HASH)
        stage("/remote/data.bin", data, DATA_HASH)
        if identity(base) != APPROVED:
            raise ValueError("The installed game changed during transfer. Retry the install.")
        promoted = []
        try:
            for path in paths:
                if exists(path):
                    os.rename(path, path + ".studio-old")
            sync()
            for path in (data, target):
                os.rename(path + ".studio-new", path)
                promoted.append(path)
                sync()
            if identity(base) != EXPECTED:
                raise ValueError("The installed files did not match the build.")
            # The legacy module shadows the new player. Keep both backups
            # until it has been moved successfully.
            retire_legacy(old, saved)
        except BaseException:
            for path in (target, data):
                if path in promoted:
                    discard(path)
            for path in (data, paths[0], paths[1]):
                if exists(path + ".studio-old"):
                    os.rename(path + ".studio-old", path)
            sync()
            raise
        for path in paths:
            discard(path + ".studio-old")
        sync()
    finally:
        discard(target + ".studio-new")
        discard(data + ".studio-new")


def main():
    try:
        from picoware.system.boards import BOARD_ID, BOARD_PICOCALC_PICO_2W
    except ImportError:
        raise ValueError("This board needs Picoware MicroPython for PicoCalc (Pico 2 W).")
    if BOARD_ID != BOARD_PICOCALC_PICO_2W:
        raise ValueError("Select a PicoCalc running the Pico 2 W build of Picoware.")
    if EXT == ".mpy":
        import sys
        if getattr(sys.implementation, "_mpy", 0) & 255 != 6:
            raise ValueError("This firmware does not support MicroPython v6 bytecode.")
    from picoware.system.storage import Storage
    sd = Storage()
    if not sd.mount_vfs():
        raise OSError("Could not mount the SD card. Insert it and retry.")
    apps = "/sd/picoware/apps"
    games = apps + "/games"
    for path in ("/sd/picoware", apps, games):
        if not exists(path):
            os.mkdir(path)

    # AppLoader imports by basename and searches apps before apps/games.
    # A previous export must not silently shadow the verified game.
    old = apps + "/" + APP_NAME + ".py"
    saved = old + ".studio-previous"
    compiled = apps + "/" + APP_NAME + ".mpy"
    if exists(compiled):
        raise ValueError("Move the conflicting module " + compiled + " off the card and retry.")
    if exists(old):
        if exists(saved):
            raise ValueError("Keep both copies safe. Move " + saved + " off the card and retry.")
        previous = checksum(old)
        if not LEGACY_APPROVED:
            return "LEGACY " + previous
        if previous != LEGACY_APPROVED:
            raise ValueError("The previous Apps copy changed. Check the SD card and retry.")

    conflict = install(games, old, saved)
    if conflict:
        return "CONFLICT " + conflict


conflict = True  # Never request a reboot on a failed transfer.
try:
    conflict = main()
    if conflict:
        print("STUDIO_" + conflict)
    else:
        print("STUDIO_VERIFIED " + EXPECTED)
except Exception as error:
    print("STUDIO_ERROR " + str(error))
