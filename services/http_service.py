from werkzeug.serving import WSGIRequestHandler


class NoReminderCheckLogHandler(WSGIRequestHandler):
    def log_request(self, code="-", size="-"):
        if self.path.startswith("/reminder/check"):
            return

        super().log_request(code, size)
