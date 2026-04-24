# config/logger.py

RESET  = "\033[0m"
BOLD   = "\033[1m"

class C:
    RED     = "\033[91m"
    GREEN   = "\033[92m"
    YELLOW  = "\033[93m"
    BLUE    = "\033[94m"
    MAGENTA = "\033[95m"
    CYAN    = "\033[96m"
    WHITE   = "\033[97m"
    GRAY    = "\033[90m"

def log(tag: str, msg: str, color: str = C.WHITE):
    now = __import__("datetime").datetime.now().strftime("%H:%M:%S")
    print(f"{C.GRAY}[{now}]{RESET} {color}{BOLD}[{tag}]{RESET} {msg}")

# Shortcuts
def log_http(msg):     log("HTTP",      msg, C.CYAN)
def log_ws(msg):       log("WS",        msg, C.BLUE)
def log_ask(msg):      log("ASK",       msg, C.GREEN)
def log_bot(msg):      log("BOT",       msg, C.MAGENTA)
def log_tuya(msg):     log("TUYA",      msg, C.YELLOW)
def log_reminder(msg): log("REMINDER",  msg, C.YELLOW)
def log_error(msg):    log("ERROR",     msg, C.RED)
def log_filter(msg):   log("FILTER",    msg, C.GRAY)
def log_calendar(msg): log("CALENDAR",  msg, C.CYAN)
def log_event(msg):    log("EVENT",     msg, C.GREEN)