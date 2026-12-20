"""Optional desktop progress for start-editor.sh. CMake stays in the launcher."""
import os
import re
import subprocess
import sys
import time
from collections import deque
from pathlib import Path
from queue import Empty, Queue
from threading import Thread


def progress(line):
    """Read Make percentages and Ninja completed/total counts."""
    match = re.match(r"\[\s*(\d+)(?:%|/(\d+))\]\s*(.*)", line)
    if not match:
        return None
    count, total, task = match.groups()
    percent = min(100, 100 * int(count) // max(1, int(total or 100)))
    name = task.rsplit("/", 1)[-1]
    if "Building CXX object" in task:
        task = "Compiling " + re.sub(r"\.(o|obj)$", "", name)
    elif "Linking" in task:
        task = "Linking Pico Scene Studio"
    return percent, task


def run(root, tk, command):
    from tkinter import ttk
    from tkinter.scrolledtext import ScrolledText

    root.withdraw()
    root.title("Starting Pico Scene Studio")
    root.resizable(False, False)
    root.protocol("WM_DELETE_WINDOW", root.withdraw)
    bg, text, muted, accent = "#172331", "#f0f6ff", "#b3c6d9", "#6ae0c6"
    root.configure(bg=bg)
    panel = tk.Frame(root, bg=bg, padx=24, pady=20)
    panel.pack(fill="both", expand=True)
    panel.columnconfigure(1, weight=1)

    def label(value, size=10, color=muted, weight="normal"):
        return tk.Label(panel, text=value, bg=bg, fg=color, font=("sans", size, weight),
                        anchor="w", padx=0, pady=0)

    try:
        icon = tk.PhotoImage(file=str(Path(__file__).with_name("studio.png"))).subsample(10)
        root.iconphoto(True, icon)
        tk.Label(panel, image=icon, bg=bg).grid(row=0, column=0, rowspan=2, padx=(0, 14))
    except tk.TclError:
        pass
    label("Pico Scene Studio", 16, text, "bold").grid(row=0, column=1, sticky="w")
    stage = label("Checking build")
    stage.grid(row=1, column=1, sticky="w")
    number = label("", 14, accent, "bold")
    number.grid(row=0, column=2, rowspan=2, sticky="e")
    style = ttk.Style(root)
    style.theme_use("clam")
    style.configure("Horizontal.TProgressbar", troughcolor="#344659", background=accent,
                    borderwidth=0, lightcolor=accent, darkcolor=accent)
    bar = ttk.Progressbar(panel, mode="indeterminate", length=420)
    bar.grid(row=2, column=0, columnspan=3, sticky="ew", pady=(20, 12))
    bar.start(16)
    detail = label("Preparing the editor…")
    detail.grid(row=3, column=0, columnspan=3, sticky="w")
    elapsed = label("", 9)
    elapsed.grid(row=4, column=0, columnspan=2, sticky="w", pady=(15, 0))
    button = tk.Button(panel, text="Hide", command=root.withdraw, bg="#31465c", fg=text,
                       activebackground="#405a73", activeforeground=text, relief="flat",
                       highlightthickness=0, padx=15, pady=4)
    button.grid(row=4, column=2, sticky="e", pady=(15, 0))

    output = Queue()
    history = deque(maxlen=150)
    started = time.monotonic()
    process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               universal_newlines=True, errors="replace")

    def read_build():
        for line in process.stdout:
            try:
                print(line, end="", flush=True)
            except OSError:
                pass  # A desktop launcher may close its output pipe.
            output.put(line.rstrip())
        output.put(process.wait())

    def poll():
        seconds = int(time.monotonic() - started)
        elapsed.configure(text=f"Elapsed  {seconds // 60:02d}:{seconds % 60:02d}")
        for _ in range(250):
            try:
                line = output.get_nowait()
            except Empty:
                break
            if isinstance(line, int):
                if not line:
                    root.destroy()
                    return
                root.after_cancel(show)
                bar.stop()
                bar.grid_remove()
                number.configure(text="")
                stage.configure(text="Build failed", fg="#ffad98")
                detail.configure(text="CMake stopped. Check the build output below.")
                log = ScrolledText(panel, width=65, height=12, wrap="word", bg="#101923",
                                   fg=text, relief="flat", padx=8, pady=8)
                log.grid(row=5, column=0, columnspan=3, pady=(14, 0), sticky="ew")
                log.insert("end", "\n".join(history))
                log.configure(state="disabled")
                log.see("end")
                root.protocol("WM_DELETE_WINDOW", root.destroy)
                button.configure(text="Close", command=root.destroy)
                root.deiconify()
                return
            history.append(line)
            if line == "Configuring Pico Scene Studio":
                stage.configure(text="Configuring the project")
                detail.configure(text="Checking tools and engine dependencies…")
            elif line == "Building Pico Scene Studio":
                stage.configure(text="Building the editor")
                detail.configure(text="Checking for changes…")
            result = progress(line)
            if result:
                percent, task = result
                if percent == 0:
                    continue  # Ninja checks its build files before it knows the total.
                bar.stop()
                bar.configure(mode="determinate", value=percent)
                number.configure(text=f"{percent}%")
                detail.configure(text=task if len(task) <= 48 else task[:45] + "…")
        root.after(70, poll)

    Thread(target=read_build, daemon=True).start()
    show = root.after(350, root.deiconify)
    poll()
    root.mainloop()
    return process.wait()


if __name__ == "__main__":
    command = ["sh", sys.argv[1]]
    try:
        import tkinter as tk
        window = tk.Tk()
    except (ImportError, RuntimeError):
        os.execvp("sh", command)
    except tk.TclError:
        os.execvp("sh", command)
    sys.exit(run(window, tk, command))
