from app_core import app
from flask import render_template


@app.get("/app")
def app_page():
    return render_template("home.html")


@app.get("/calendar-upload")
def calendar_upload_page():
    return render_template("calendar_upload.html")


@app.get("/documents-upload")
def documents_upload_page():
    return render_template("documents_upload.html")


@app.get("/firmware-update")
def firmware_update_page():
    return render_template("firmware_update.html")
