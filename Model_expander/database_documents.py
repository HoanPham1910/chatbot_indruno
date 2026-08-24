# Model_expander/database_documents.py
# Module riêng cho upload tài liệu PDF/DOC và hỏi đáp theo device_key.
# Dùng chung kết nối DB từ Model_expander/database.py

import os
import re
from typing import Any, Optional

from Model_expander.database import get_db_connection


# =========================================================
# DOCUMENT CRUD
# =========================================================

def create_document(
    device_key: str,
    gmail: Optional[str],
    filename: str,
    original_name: Optional[str],
    file_path: str,
    file_type: str = "pdf",
    status: str = "processing",
) -> int:
    """
    Tạo record trong bảng documents.
    Return: document_id
    """

    if not device_key:
        raise ValueError("Missing device_key")

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute("""
            INSERT INTO documents (
                device_key,
                gmail,
                filename,
                original_name,
                file_path,
                file_type,
                status
            )
            VALUES (%s, %s, %s, %s, %s, %s, %s)
            RETURNING id
        """, (
            device_key,
            gmail,
            filename,
            original_name or filename,
            file_path,
            file_type,
            status,
        ))

        document_id = cur.fetchone()[0]
        conn.commit()

        return document_id

    except Exception:
        if conn:
            conn.rollback()
        raise

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()


def update_document_status(
    document_id: int,
    status: str,
    total_pages: Optional[int] = None,
    total_chunks: Optional[int] = None,
    mark_processed: bool = False,
) -> bool:
    """
    Cập nhật trạng thái xử lý file:
    uploaded / processing / ready / failed
    """

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute("""
            UPDATE documents
            SET status = %s,
                total_pages = COALESCE(%s, total_pages),
                total_chunks = COALESCE(%s, total_chunks),
                processed_at = CASE
                    WHEN %s THEN CURRENT_TIMESTAMP
                    ELSE processed_at
                END
            WHERE id = %s
        """, (
            status,
            total_pages,
            total_chunks,
            mark_processed,
            document_id,
        ))

        affected = cur.rowcount
        conn.commit()

        return affected > 0

    except Exception:
        if conn:
            conn.rollback()
        raise

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()


def get_document(document_id: int, device_key: Optional[str] = None) -> Optional[dict[str, Any]]:
    """
    Lấy thông tin 1 document.
    Nếu có device_key thì kiểm tra document phải thuộc device đó.
    """

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        if device_key:
            cur.execute("""
                SELECT id, device_key, gmail, filename, original_name,
                       file_path, file_type, status, total_pages,
                       total_chunks, uploaded_at, processed_at
                FROM documents
                WHERE id = %s AND device_key = %s
                LIMIT 1
            """, (document_id, device_key))
        else:
            cur.execute("""
                SELECT id, device_key, gmail, filename, original_name,
                       file_path, file_type, status, total_pages,
                       total_chunks, uploaded_at, processed_at
                FROM documents
                WHERE id = %s
                LIMIT 1
            """, (document_id,))

        row = cur.fetchone()

        if not row:
            return None

        return {
            "id": row[0],
            "device_key": row[1],
            "gmail": row[2],
            "filename": row[3],
            "original_name": row[4],
            "file_path": row[5],
            "file_type": row[6],
            "status": row[7],
            "total_pages": row[8],
            "total_chunks": row[9],
            "uploaded_at": row[10],
            "processed_at": row[11],
        }

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()


def list_documents_by_device(device_key: str) -> list[dict[str, Any]]:
    """
    Liệt kê tài liệu theo device_key.
    Dùng cho web hiển thị file đã upload của thiết bị.
    """

    if not device_key:
        return []

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute("""
            SELECT id, filename, original_name, file_type, status,
                   total_pages, total_chunks, uploaded_at, processed_at
            FROM documents
            WHERE device_key = %s
            ORDER BY uploaded_at DESC, id DESC
        """, (device_key,))

        rows = cur.fetchall()

        return [
            {
                "id": r[0],
                "filename": r[1],
                "original_name": r[2],
                "file_type": r[3],
                "status": r[4],
                "total_pages": r[5],
                "total_chunks": r[6],
                "uploaded_at": r[7],
                "processed_at": r[8],
            }
            for r in rows
        ]

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()


def delete_document(document_id: int, device_key: str, delete_file: bool = True) -> bool:
    """
    Xóa document theo device_key.
    document_chunks sẽ tự xóa nhờ ON DELETE CASCADE.
    Nếu delete_file=True thì xóa luôn file PDF gốc trên server.
    """

    doc = get_document(document_id, device_key=device_key)

    if not doc:
        return False

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute("""
            DELETE FROM documents
            WHERE id = %s AND device_key = %s
        """, (document_id, device_key))

        affected = cur.rowcount
        conn.commit()

        if affected > 0 and delete_file:
            file_path = doc.get("file_path")
            if file_path and os.path.exists(file_path):
                try:
                    os.remove(file_path)
                except Exception:
                    # Không rollback DB nếu xóa file vật lý lỗi.
                    pass

        return affected > 0

    except Exception:
        if conn:
            conn.rollback()
        raise

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()


# =========================================================
# CHUNK CRUD
# =========================================================

def insert_document_chunk(
    document_id: int,
    device_key: str,
    chunk_index: int,
    page_number: int,
    content: str,
) -> int:
    """
    Lưu 1 chunk/page vào document_chunks.
    Return: chunk_id
    """

    if not content or not content.strip():
        raise ValueError("Empty chunk content")

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute("""
            INSERT INTO document_chunks (
                document_id,
                device_key,
                chunk_index,
                page_number,
                content
            )
            VALUES (%s, %s, %s, %s, %s)
            RETURNING id
        """, (
            document_id,
            device_key,
            chunk_index,
            page_number,
            content.strip(),
        ))

        chunk_id = cur.fetchone()[0]
        conn.commit()

        return chunk_id

    except Exception:
        if conn:
            conn.rollback()
        raise

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()


def insert_document_chunks_bulk(
    document_id: int,
    device_key: str,
    chunks: list[dict[str, Any]],
) -> int:
    """
    Lưu nhiều chunk một lần.
    chunks format:
    [
        {
            "chunk_index": 0,
            "page_number": 1,
            "content": "..."
        }
    ]
    Return: số chunk đã insert.
    """

    if not chunks:
        return 0

    values = []

    for item in chunks:
        content = (item.get("content") or "").strip()
        if not content:
            continue

        values.append((
            document_id,
            device_key,
            int(item.get("chunk_index", len(values))),
            int(item.get("page_number", 1)),
            content,
        ))

    if not values:
        return 0

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.executemany("""
            INSERT INTO document_chunks (
                document_id,
                device_key,
                chunk_index,
                page_number,
                content
            )
            VALUES (%s, %s, %s, %s, %s)
        """, values)

        conn.commit()

        return len(values)

    except Exception:
        if conn:
            conn.rollback()
        raise

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()


def clear_chunks_for_document(document_id: int, device_key: Optional[str] = None) -> int:
    """
    Xóa toàn bộ chunk của một document.
    Dùng khi muốn xử lý lại file.
    """

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        if device_key:
            cur.execute("""
                DELETE FROM document_chunks
                WHERE document_id = %s AND device_key = %s
            """, (document_id, device_key))
        else:
            cur.execute("""
                DELETE FROM document_chunks
                WHERE document_id = %s
            """, (document_id,))

        affected = cur.rowcount
        conn.commit()

        return affected

    except Exception:
        if conn:
            conn.rollback()
        raise

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()


# =========================================================
# SEARCH DOCUMENT CHUNKS
# =========================================================

def _normalize_search_text(text: str) -> str:
    """
    Làm sạch câu hỏi để search keyword cơ bản.
    Giai đoạn đầu chưa dùng embedding nên search đơn giản.
    """

    text = (text or "").lower().strip()
    text = re.sub(r"[^\w\sàáảãạăắằẳẵặâấầẩẫậèéẻẽẹêếềểễệìíỉĩịòóỏõọôốồổỗộơớờởỡợùúủũụưứừửữựỳýỷỹỵđ]", " ", text)
    text = re.sub(r"\s+", " ", text).strip()

    return text


def search_document_chunks(
    device_key: str,
    question: str,
    limit: int = 5,
) -> list[dict[str, Any]]:
    """
    Search chunk theo device_key.
    Ưu tiên PostgreSQL full-text search.
    Nếu không có kết quả thì fallback ILIKE theo keyword.

    Return list:
    [
        {
            "document_id": 1,
            "filename": "...",
            "original_name": "...",
            "page_number": 2,
            "chunk_index": 1,
            "content": "..."
        }
    ]
    """

    if not device_key or not question:
        return []

    query = _normalize_search_text(question)

    if not query:
        return []

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        # 1) Full-text search đơn giản.
        cur.execute("""
            SELECT
                c.document_id,
                d.filename,
                d.original_name,
                c.page_number,
                c.chunk_index,
                c.content,
                ts_rank(
                    to_tsvector('simple', c.content),
                    plainto_tsquery('simple', %s)
                ) AS rank
            FROM document_chunks c
            JOIN documents d ON d.id = c.document_id
            WHERE c.device_key = %s
              AND d.status = 'ready'
              AND to_tsvector('simple', c.content) @@ plainto_tsquery('simple', %s)
            ORDER BY rank DESC, c.page_number ASC
            LIMIT %s
        """, (
            query,
            device_key,
            query,
            limit,
        ))

        rows = cur.fetchall()

        # 2) Fallback ILIKE nếu full-text không ra.
        if not rows:
            keywords = _extract_keywords_for_search(question)
            keywords = keywords[:5]

            if not keywords:
                return []

            where_parts = []
            params = [device_key]

            for kw in keywords:
                where_parts.append("c.content ILIKE %s")
                params.append(f"%{kw}%")

            params.append(limit)

            sql = f"""
                SELECT
                    c.document_id,
                    d.filename,
                    d.original_name,
                    c.page_number,
                    c.chunk_index,
                    c.content,
                    0 AS rank
                FROM document_chunks c
                JOIN documents d ON d.id = c.document_id
                WHERE c.device_key = %s
                  AND d.status = 'ready'
                  AND ({' OR '.join(where_parts)})
                ORDER BY c.page_number ASC
                LIMIT %s
            """

            cur.execute(sql, tuple(params))
            rows = cur.fetchall()

        return [
            {
                "document_id": r[0],
                "filename": r[1],
                "original_name": r[2] or r[1],
                "page_number": r[3],
                "chunk_index": r[4],
                "content": r[5],
                "rank": float(r[6] or 0),
            }
            for r in rows
        ]

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()


def get_neighbor_chunks(
    device_key: str,
    document_id: int,
    page_number: int,
    window: int = 1,
) -> list[dict[str, Any]]:
    """
    Lấy thêm trang trước/sau để tránh mất ý khi nội dung bị vắt trang.
    Ví dụ search trúng page 5, window=1 sẽ lấy page 4,5,6.
    """

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute("""
            SELECT
                c.document_id,
                d.filename,
                d.original_name,
                c.page_number,
                c.chunk_index,
                c.content
            FROM document_chunks c
            JOIN documents d ON d.id = c.document_id
            WHERE c.device_key = %s
              AND c.document_id = %s
              AND c.page_number BETWEEN %s AND %s
              AND d.status = 'ready'
            ORDER BY c.page_number ASC, c.chunk_index ASC
        """, (
            device_key,
            document_id,
            max(1, page_number - window),
            page_number + window,
        ))

        rows = cur.fetchall()

        return [
            {
                "document_id": r[0],
                "filename": r[1],
                "original_name": r[2] or r[1],
                "page_number": r[3],
                "chunk_index": r[4],
                "content": r[5],
            }
            for r in rows
        ]

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()


def build_document_context(
    device_key: str,
    question: str,
    limit: int = 3,
    include_neighbors: bool = True,
) -> tuple[str, list[dict[str, Any]]]:
    """
    Tạo context đưa vào LLM.
    Return:
    - context_text
    - sources
    """

    hits = search_document_chunks(
        device_key=device_key,
        question=question,
        limit=limit,
    )

    if not hits:
        return "", []

    chunks: list[dict[str, Any]] = []
    seen = set()

    for hit in hits:
        related = [hit]

        if include_neighbors:
            related = get_neighbor_chunks(
                device_key=device_key,
                document_id=hit["document_id"],
                page_number=hit["page_number"],
                window=1,
            )

        for item in related:
            key = (
                item["document_id"],
                item["page_number"],
                item["chunk_index"],
            )

            if key in seen:
                continue

            seen.add(key)
            chunks.append(item)

    chunks.sort(key=lambda x: (
        x["document_id"],
        x["page_number"],
        x["chunk_index"],
    ))

    parts = [
        "=== TÀI LIỆU CỦA THIẾT BỊ ===",
        "Chỉ dùng thông tin trong phần tài liệu bên dưới để trả lời.",
        "Nếu không thấy thông tin, hãy nói: Mình chưa tìm thấy thông tin này trong tài liệu đã nạp.",
        "",
    ]

    sources = []

    for item in chunks:
        title = item["original_name"] or item["filename"]
        page = item["page_number"]

        parts.append(f"[File: {title} | Trang: {page}]")
        parts.append(item["content"].strip())
        parts.append("")

        sources.append({
            "document_id": item["document_id"],
            "filename": item["filename"],
            "original_name": title,
            "page_number": page,
            "chunk_index": item["chunk_index"],
        })

    return "\n".join(parts).strip(), sources


def device_has_ready_documents(device_key: str) -> bool:
    """
    Kiểm tra thiết bị đã có tài liệu sẵn sàng chưa.
    """

    if not device_key:
        return False

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute("""
            SELECT 1
            FROM documents
            WHERE device_key = %s
              AND status = 'ready'
            LIMIT 1
        """, (device_key,))

        return cur.fetchone() is not None

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()
def _extract_keywords_for_search(question: str) -> list[str]:
    text = _normalize_search_text(question)

    stopwords = {
        "là", "gì", "nào", "khi", "bao", "giờ", "mấy", "ở", "đâu",
        "có", "không", "ko", "vậy", "thì", "cho", "tôi", "em", "anh",
        "bạn", "mình", "của", "trong", "theo", "về", "với", "và",
        "diễn", "ra", "ngày", "lúc",

        "the", "a", "an", "is", "are", "what", "when", "where", "how",
        "in", "on", "at", "of", "to",
    }

    words = re.findall(
        r"[a-zA-Z0-9àáảãạăắằẳẵặâấầẩẫậèéẻẽẹêếềểễệìíỉĩịòóỏõọôốồổỗộơớờởỡợùúủũụưứừửữựỳýỷỹỵđ]+",
        text.lower()
    )

    keywords = []

    for w in words:
        if len(w) < 2:
            continue
        if w in stopwords:
            continue
        if w not in keywords:
            keywords.append(w)

    return keywords[:8]