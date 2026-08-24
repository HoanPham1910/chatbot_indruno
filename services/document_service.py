import os
import pdfplumber
import pytesseract

from PIL import Image, ImageOps, ImageFilter
from pdf2image import convert_from_path

from config.logger import log_event, log_error


def split_text_to_chunks(
    text: str,
    chunk_size: int = 1500,
    overlap: int = 200
) -> list[str]:
    text = (text or "").strip()

    if not text:
        return []

    chunks = []
    start = 0
    n = len(text)

    while start < n:
        end = min(start + chunk_size, n)

        if end < n:
            cut_area = text[start:end]
            cut_pos = max(
                cut_area.rfind("\n"),
                cut_area.rfind(". ")
            )

            if cut_pos > int(chunk_size * 0.55):
                end = start + cut_pos + 1

        part = text[start:end].strip()

        if part:
            chunks.append(part)

        if end >= n:
            break

        start = max(0, end - overlap)

    return chunks


def is_good_pdf_text(text: str) -> bool:
    if not text or len(text.strip()) < 300:
        return False

    weird_chars = sum(1 for c in text if c in "�□■●◆")

    if weird_chars > 5:
        return False

    letters = sum(1 for c in text if c.isalpha())

    if letters < 150:
        return False

    return True


def preprocess_ocr_image(img: Image.Image) -> Image.Image:
    img = img.convert("L")
    img = ImageOps.autocontrast(img)
    img = img.filter(ImageFilter.SHARPEN)
    return img


def ocr_pdf_pages(path: str) -> tuple[list[dict], int]:
    chunks = []

    images = convert_from_path(
        path,
        dpi=250,
        fmt="png"
    )

    total_pages = len(images)

    for page_number, img in enumerate(images, start=1):
        img = preprocess_ocr_image(img)

        text = pytesseract.image_to_string(
            img,
            lang="vie+eng",
            config="--oem 3 --psm 6"
        )

        text = (text or "").strip()

        if not text:
            log_event(f"[DOCUMENT OCR] page={page_number} empty")
            continue

        parts = split_text_to_chunks(
            text,
            chunk_size=1800,
            overlap=200
        )

        for part in parts:
            chunks.append({
                "chunk_index": len(chunks),
                "page_number": page_number,
                "content": part,
            })

        log_event(
            f"[DOCUMENT OCR] page={page_number}/{total_pages} "
            f"chars={len(text)} chunks={len(parts)}"
        )

    return chunks, total_pages


def extract_pdf_pages(path: str) -> tuple[list[dict], int]:
    chunks = []
    total_pages = 0
    full_text = ""

    try:
        with pdfplumber.open(path) as pdf:
            total_pages = len(pdf.pages)

            for idx, page in enumerate(pdf.pages, start=1):
                text = page.extract_text() or ""
                text = text.strip()

                if not text:
                    continue

                full_text += "\n" + text

                chunks.append({
                    "chunk_index": len(chunks),
                    "page_number": idx,
                    "content": text,
                })

    except Exception as e:
        log_error(f"[PDF TEXT EXTRACT ERROR] {e}")
        chunks = []
        full_text = ""

    if chunks and is_good_pdf_text(full_text):
        log_event(
            f"[DOCUMENT PDF] using text layer | pages={total_pages} chars={len(full_text)}"
        )
        return chunks, total_pages

    log_event(
        f"[DOCUMENT PDF] text layer bad, fallback OCR | pages={total_pages} chars={len(full_text)}"
    )

    return ocr_pdf_pages(path)


def extract_text_from_pdf(path: str) -> str:
    pages = []

    with pdfplumber.open(path) as pdf:
        for page in pdf.pages:
            text = page.extract_text()

            if text:
                pages.append(text)

    return "\n".join(pages)


def extract_txt_chunks(path: str) -> tuple[list[dict], int]:
    with open(path, "rb") as f:
        raw = f.read()

    text = raw.decode("utf-8", errors="ignore").strip()
    parts = split_text_to_chunks(text)

    chunks = [
        {
            "chunk_index": idx,
            "page_number": 1,
            "content": part,
        }
        for idx, part in enumerate(parts)
    ]

    return chunks, 1


def extract_docx_chunks(path: str) -> tuple[list[dict], int]:
    try:
        from docx import Document
    except Exception as e:
        raise RuntimeError(
            "Server chưa cài python-docx. Cài bằng: pip install python-docx"
        ) from e

    doc = Document(path)

    text = "\n".join(
        p.text for p in doc.paragraphs
        if p.text and p.text.strip()
    )

    parts = split_text_to_chunks(text)

    chunks = [
        {
            "chunk_index": idx,
            "page_number": 1,
            "content": part,
        }
        for idx, part in enumerate(parts)
    ]

    return chunks, 1


def extract_document_chunks(path: str, filename: str) -> tuple[list[dict], int, str]:
    ext = os.path.splitext(filename.lower())[1]

    if ext == ".pdf":
        chunks, total_pages = extract_pdf_pages(path)
        return chunks, total_pages, "pdf"

    if ext == ".txt":
        chunks, total_pages = extract_txt_chunks(path)
        return chunks, total_pages, "txt"

    if ext == ".docx":
        chunks, total_pages = extract_docx_chunks(path)
        return chunks, total_pages, "docx"

    raise RuntimeError(f"Chưa hỗ trợ loại file: {ext}")
