import os

from flask import request, jsonify

from app_core import app
from config.logger import log_error

from services.session_service import (
    _current_user_email,
    _current_device_key,
    _device_documents_folder,
    _unique_safe_filename,
)

from services.document_service import extract_document_chunks

from Model_expander.database_documents import (
    create_document,
    update_document_status,
    insert_document_chunks_bulk,
    list_documents_by_device,
    delete_document,
)


# =========================================================
# CHATBOT DOCUMENT UPLOAD
# =========================================================

@app.post("/api/documents/upload")
def api_documents_upload():
    files = request.files.getlist("files")
    gmail = _current_user_email()
    device_key = _current_device_key()

    if not device_key:
        return jsonify({
            "success": False,
            "message": "Không tìm thấy device_key. Vui lòng đăng nhập bằng Device Key trước."
        }), 400

    if not files:
        return jsonify({
            "success": False,
            "message": "Không có file"
        }), 400

    device_folder = _device_documents_folder(device_key)

    uploaded_docs = []
    failed = []
    total_chunks_created = 0

    for file in files:
        original_name = file.filename or "document.pdf"
        filename = _unique_safe_filename(original_name)
        save_path = os.path.join(device_folder, filename)

        document_id = None

        try:
            file.save(save_path)

            ext = os.path.splitext(filename.lower())[1].replace(".", "") or "file"

            document_id = create_document(
                device_key=device_key,
                gmail=gmail,
                filename=filename,
                original_name=original_name,
                file_path=save_path,
                file_type=ext,
                status="processing",
            )

            chunks, total_pages, file_type = extract_document_chunks(
                save_path,
                filename
            )

            if not chunks:
                update_document_status(
                    document_id=document_id,
                    status="failed",
                    total_pages=total_pages,
                    total_chunks=0,
                    mark_processed=True,
                )

                failed.append({
                    "file": original_name,
                    "reason": "Không đọc được nội dung text từ file. Nếu là PDF scan ảnh thì cần OCR."
                })

                continue

            inserted = insert_document_chunks_bulk(
                document_id=document_id,
                device_key=device_key,
                chunks=chunks,
            )

            update_document_status(
                document_id=document_id,
                status="ready",
                total_pages=total_pages,
                total_chunks=inserted,
                mark_processed=True,
            )

            total_chunks_created += inserted

            uploaded_docs.append({
                "id": document_id,
                "filename": filename,
                "originalName": original_name,
                "file_type": file_type,
                "total_pages": total_pages,
                "total_chunks": inserted,
                "status": "ready",
            })

        except Exception as e:
            log_error(f"[DOCUMENT UPLOAD] {original_name}: {e}")

            if document_id:
                try:
                    update_document_status(
                        document_id=document_id,
                        status="failed",
                        mark_processed=True,
                    )
                except Exception:
                    pass

            failed.append({
                "file": original_name,
                "reason": str(e),
            })

    return jsonify({
        "success": True,
        "documents": len(uploaded_docs),
        "chunks": total_chunks_created,
        "failed": failed,
        "files": uploaded_docs,
    })


@app.get("/api/documents/files")
def api_documents_files():
    device_key = _current_device_key()

    if not device_key:
        return jsonify({
            "success": False,
            "message": "Không tìm thấy device_key",
            "files": [],
        }), 400

    docs = list_documents_by_device(device_key)
    files = []

    for d in docs:
        files.append({
            "id": d["id"],
            "filename": d["filename"],
            "originalName": d["original_name"] or d["filename"],
            "file_type": d["file_type"],
            "status": d["status"],
            "total_pages": d["total_pages"],
            "total_chunks": d["total_chunks"],
            "uploadedAt": d["uploaded_at"].timestamp() * 1000 if d["uploaded_at"] else None,
            "processedAt": d["processed_at"].timestamp() * 1000 if d["processed_at"] else None,
        })

    return jsonify({
        "success": True,
        "files": files,
    })


@app.delete("/api/documents/<int:document_id>")
def api_documents_delete(document_id):
    device_key = _current_device_key()

    if not device_key:
        return jsonify({
            "success": False,
            "message": "Không tìm thấy device_key"
        }), 400

    ok = delete_document(
        document_id=document_id,
        device_key=device_key,
        delete_file=True,
    )

    return jsonify({
        "success": ok,
        "message": "Đã xóa tài liệu" if ok else "Không tìm thấy tài liệu",
    })
