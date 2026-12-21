// Viewpoints (MIT License) - See LICENSE file
#pragma once

#include <string>
#include <vector>
#include <functional>
#include <cstddef>
#include <cstdint>

// Load safety limits. maxRows 0 still means unlimited (CLI `-n 0`).
constexpr size_t kDefaultMaxRows = 20'000'000;
constexpr size_t kMaxColumns = 4096;
constexpr size_t kMaxAsciiLineBytes = 1'000'000;
constexpr size_t kMaxStdinSnapshotLines = 20'000'000;
constexpr size_t kMaxStdinSnapshotBytes = 512ull * 1024 * 1024;
constexpr size_t kMaxPngBlobBytes = 256 * 1024;
constexpr uint32_t kMaxPngDecodeDim = 1024;
constexpr size_t kMaxPointImageCols = 3;

struct PointImage {
    std::string label;
    std::vector<uint8_t> bytes;
};

// True if bytes look like a PNG whose IHDR width/height are in (0, maxDim]
// and whose size is at most maxBytes. Used before wxImage decode.
inline bool pngIhdrWithinLimits(const uint8_t* p, size_t len,
                                size_t maxBytes = kMaxPngBlobBytes,
                                uint32_t maxDim = kMaxPngDecodeDim) {
    if (!p || len < 24 || len > maxBytes) return false;
    if (p[0] != 0x89 || p[1] != 'P' || p[2] != 'N' || p[3] != 'G') return false;
    if (p[12] != 'I' || p[13] != 'H' || p[14] != 'D' || p[15] != 'R') return false;
    uint32_t w = (uint32_t(p[16]) << 24) | (uint32_t(p[17]) << 16) |
                 (uint32_t(p[18]) << 8) | uint32_t(p[19]);
    uint32_t h = (uint32_t(p[20]) << 24) | (uint32_t(p[21]) << 16) |
                 (uint32_t(p[22]) << 8) | uint32_t(p[23]);
    return w > 0 && h > 0 && w <= maxDim && h <= maxDim;
}

inline bool isJpegBlob(const uint8_t* p, size_t len) {
    return p && len >= 3 && p[0] == 0xFF && p[1] == 0xD8 && p[2] == 0xFF;
}

// True if bytes look like a JPEG whose SOF width/height are in (0, maxDim]
// and whose size is at most maxBytes. Used before wxImage decode.
inline bool jpegSofWithinLimits(const uint8_t* p, size_t len,
                                size_t maxBytes = kMaxPngBlobBytes,
                                uint32_t maxDim = kMaxPngDecodeDim) {
    if (!isJpegBlob(p, len) || len > maxBytes) return false;
    size_t pos = 2;
    while (pos + 4 <= len) {
        if (p[pos] != 0xFF) return false;
        while (pos < len && p[pos] == 0xFF) pos++;
        if (pos >= len) return false;
        uint8_t marker = p[pos++];
        if (marker == 0xD9 || marker == 0xDA) return false; // EOI / SOS before SOF
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD8)) continue; // standalone
        if (pos + 2 > len) return false;
        uint16_t segLen = (uint16_t(p[pos]) << 8) | uint16_t(p[pos + 1]);
        if (segLen < 2 || pos + segLen > len) return false;
        bool isSof = (marker >= 0xC0 && marker <= 0xCF &&
                      marker != 0xC4 && marker != 0xC8 && marker != 0xCC);
        if (isSof) {
            if (segLen < 7) return false;
            uint32_t h = (uint32_t(p[pos + 3]) << 8) | uint32_t(p[pos + 4]);
            uint32_t w = (uint32_t(p[pos + 5]) << 8) | uint32_t(p[pos + 6]);
            return w > 0 && h > 0 && w <= maxDim && h <= maxDim;
        }
        pos += segLen;
    }
    return false;
}

inline bool imageBlobWithinLimits(const uint8_t* p, size_t len,
                                  size_t maxBytes = kMaxPngBlobBytes,
                                  uint32_t maxDim = kMaxPngDecodeDim) {
    return pngIhdrWithinLimits(p, len, maxBytes, maxDim) ||
           jpegSofWithinLimits(p, len, maxBytes, maxDim);
}

struct ColumnMeta {
    bool isCategorical = false;
    std::vector<std::string> categories; // sorted alphabetically; index = float value stored in data
};

struct DataSet {
    std::vector<std::string> columnLabels;
    std::vector<float> data;  // row-major: data[row * numCols + col]
    std::vector<ColumnMeta> columnMeta; // parallel to columnLabels, one per column
    size_t numRows = 0;
    size_t numCols = 0;

    float value(size_t row, size_t col) const {
        return data[row * numCols + col];
    }

    // Get a column's min and max values
    void columnRange(size_t col, float& minVal, float& maxVal) const;

    // Names of parquet binary image columns (PNG/JPEG, up to kMaxPointImageCols).
    // Bytes are not stored here — DataManager::readPointImages() loads one row on demand.
    std::vector<std::string> pointImageColumnNames;
};

class DataManager {
public:
    // Load an ASCII data file. Returns true on success.
    // Progress callback receives (bytesRead, totalBytes), returns false to cancel.
    using ProgressCallback = std::function<bool(size_t bytesRead, size_t totalBytes)>;
    bool loadFile(const std::string& path, ProgressCallback progress = nullptr, size_t maxRows = 0);
    bool loadAsciiFile(const std::string& path, ProgressCallback progress = nullptr, size_t maxRows = 0);
    bool loadParquetFile(const std::string& path, ProgressCallback progress = nullptr, size_t maxRows = 0);

    const DataSet& dataset() const { return m_data; }
    const std::string& errorMessage() const { return m_error; }
    const std::string& filePath() const { return m_filePath; }

    bool hasPointImages() const { return !m_pngFileRows.empty() && !m_imageParquetCols.empty(); }
    // Load up to kMaxPointImageCols images for one dataset row from the source parquet (cached).
    bool readPointImages(size_t row, std::vector<PointImage>& out) const;

    // Remove rows where selection[row] > 0. Returns number of rows removed.
    size_t removeSelectedRows(const std::vector<int>& selection);

    // Replace dataset from pre-parsed text lines (header + data rows).
    // The first element of `lines` is the column header; the rest are data rows.
    // Returns true on success.
    bool replaceFromLines(const std::vector<std::string>& lines);

    // Save data to CSV. If selection is provided, only saves rows where selection[row] > 0.
    bool saveAsCsv(const std::string& path, const std::vector<int>& selection = {}) const;

    // Save data to Parquet. If selection is provided, only saves rows where selection[row] > 0.
    bool saveAsParquet(const std::string& path, const std::vector<int>& selection = {}) const;

private:
    void appendRowIndexColumn();
    bool isCommentLine(const std::string& line) const;
    std::vector<std::string> splitTokens(const std::string& line, char delimiter) const;
    void clearPointImageSource();

    DataSet m_data;
    std::string m_filePath;
    std::string m_error;
    char m_delimiter = ' ';  // whitespace by default

    // Lazy point images: parquet column indices and per-dataset-row file row.
    std::vector<int> m_imageParquetCols;
    std::vector<int64_t> m_pngFileRows;
    mutable int64_t m_pngCacheFileRow = -1;
    mutable std::vector<PointImage> m_imageCache;
};
