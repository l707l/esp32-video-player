#!/bin/bash
# ============================================================
# ESP32 Video Converter — Optimized MJPEG for CYD/ESP32
# ============================================================
# Converts any video to MJPEG format for ESP32 video players
# Usage: ./convert_video.sh input.mp4 [output.mjpeg]
# ============================================================

set -e

# ─── Defaults ───────────────────────────────────────────────
DISPLAY_WIDTH=240
DISPLAY_HEIGHT=320
FPS=15
QUALITY=85        # JPEG quality 1-100
MAX_FILE_SIZE_MB=50  # Target max file size (SD card constraint)
AUDIO="-an"       # Strip audio

# ─── Colors ──────────────────────────────────────────────────
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
CYAN='\033[0;36m'
NC='\033[0m' # No Color

# ─── Help ────────────────────────────────────────────────────
show_help() {
    cat << EOF
${CYAN}ESP32 Video Converter${NC}
Converts video files to MJPEG format for ESP32 Cheap Yellow Display players.

${YELLOW}Usage:${NC}
    $0 <input_video> [output_file] [options]

${YELLOW}Options:${NC}
    -w <width>   Display width (default: $DISPLAY_WIDTH)
    -h <height>  Display height (default: $DISPLAY_HEIGHT)
    -f <fps>     Frames per second (default: $FPS)
    -q <quality> JPEG quality 1-100 (default: $QUALITY)
    -s <MB>      Max file size in MB (default: $MAX_FILE_SIZE_MB)
    --rotate     Rotate video 90 degrees
    --square     Crop to square (center crop)
    --preview    Show ffmpeg command without running
    -h, --help   Show this help

${YELLOW}Examples:${NC}
    $0 movie.mp4
    $0 video.avi -w 320 -h 240 -f 20
    $0 clip.mkv -q 90 -s 100 --rotate

${YELLOW}Output format:${NC}
    - MJPEG with JPEG frames
    - No audio (ESP32 has no audio decoder)
    - RGB pixel format for color correctness
    - Optimized for SD card streaming

EOF
}

# ─── Check ffmpeg ─────────────────────────────────────────────
check_ffmpeg() {
    if ! command -v ffmpeg &> /dev/null; then
        echo -e "${RED}ERROR: ffmpeg not found!${NC}"
        echo "Install with: sudo apt install ffmpeg"
        exit 1
    fi
    ffmpeg -version | head -1
}

# ─── Calculate optimal bitrate ───────────────────────────────
# Target file size = bitrate * duration
# bitrate = (max_size_MB * 8 * 1024) / seconds
calc_bitrate() {
    local input="$1"
    local duration=$(ffprobe -v error -show_entries format=duration -of default=noprint_wrappers=1:nokey=1 "$input" 2>/dev/null | cut -d. -f1)
    if [ -z "$duration" ] || [ "$duration" -eq 0 ]; then
        duration=60  # fallback 60 seconds
    fi
    local max_bytes=$((MAX_FILE_SIZE_MB * 1024 * 1024))
    local bitrate=$((max_bytes * 8 / duration))
    echo $((bitrate / 1000))  # kbps
}

# ─── Auto-quality based on resolution + fps ─────────────────
auto_quality() {
    local total_pixels=$((DISPLAY_WIDTH * DISPLAY_HEIGHT))
    local fps_factor=$((FPS * 10 / 15))

    # Higher res + fps = lower quality needed to fit
    if [ $total_pixels -gt 76800 ]; then  # > 240x320
        QUALITY=75
    else
        QUALITY=85
    fi
}

# ─── Get video info ───────────────────────────────────────────
get_video_info() {
    ffprobe -v error \
        -select_streams v:0 \
        -show_entries stream=width,height,duration,r_frame_rate \
        -of default=noprint_wrappers=1 "$1" 2>/dev/null
}

# ─── Main conversion ──────────────────────────────────────────
convert_video() {
    local input="$1"
    local output="$2"

    echo -e "${BLUE}═══════════════════════════════════════════${NC}"
    echo -e "${BLUE}  ESP32 MJPEG Video Converter${NC}"
    echo -e "${BLUE}═══════════════════════════════════════════${NC}"
    echo ""
    echo -e "${CYAN}Input:${NC}   $input"
    echo -e "${CYAN}Output:${NC}  $output"
    echo -e "${CYAN}Size:${NC}    ${DISPLAY_WIDTH}x${DISPLAY_HEIGHT}"
    echo -e "${CYAN}FPS:${NC}     $FPS"
    echo -e "${CYAN}Quality:${NC} $QUALITY%"
    echo ""

    # Check input exists
    if [ ! -f "$input" ]; then
        echo -e "${RED}ERROR: File not found: $input${NC}"
        exit 1
    fi

    # Get source info
    echo -e "${YELLOW}Source info:${NC}"
    local src_info=$(get_video_info "$input")
    local src_w=$(echo "$src_info" | grep "width=" | head -1 | cut -d= -f2)
    local src_h=$(echo "$src_info" | grep "height=" | head -1 | cut -d= -f2)
    local src_dur=$(echo "$src_info" | grep "duration=" | head -1 | cut -d= -f2)
    echo "  ${src_w}x${src_h}, ${src_dur}s"

    # Calculate optimal quality
    auto_quality

    # Calculate target bitrate
    local target_bitrate=$(calc_bitrate "$input")
    local video_bitrate="${target_bitrate}k"

    echo -e "${YELLOW}Target bitrate:${NC} $video_bitrate"
    echo ""

    # Build ffmpeg command
    local filter=""
    localvf=""

    # Scaling filter
    if [ "$SQUARE" = "1" ]; then
        # Center crop to square, then scale
        local min_dim=$((DISPLAY_WIDTH < DISPLAY_HEIGHT ? DISPLAY_WIDTH : DISPLAY_HEIGHT))
        filter="crop=in_w:min_h\\:in_w,scale=${DISPLAY_WIDTH}:${DISPLAY_HEIGHT}:force_original_aspect_ratio=increase"
    else
        filter="scale=${DISPLAY_WIDTH}:${DISPLAY_HEIGHT}:force_original_aspect_ratio=down"
    fi

    # Rotation
    if [ "$ROTATE" = "1" ]; then
        filter="transpose=1,$filter"
    fi

    # Pixel format (RGB for ESP32 GFX library)
    filter="${filter},format=yuv420p"

    # Progress display
    echo -e "${GREEN}Converting...${NC}"
    echo ""

    local ffmpeg_cmd="ffmpeg -y -i \"$input\" \
        -c:v mjpeg \
        -q:v $((100 - QUALITY)) \
        -b:v $video_bitrate \
        -r $FPS \
        -an \
        -pix_fmt yuv420p \
        -vf \"$filter\" \
        -progress pipe:1 \
        \"$output\""

    echo -e "${CYAN}Running ffmpeg...${NC}"
    echo ""

    # Execute with progress
    eval $ffmpeg_cmd 2>&1 | while IFS= read -r line; do
        if [[ "$line" == "frame="* ]]; then
            # Extract frame number
            frame=$(echo "$line" | awk '{print $2}')
            echo -ne "\r  Frame: $frame   "
        elif [[ "$line" == "time="* ]]; then
            time=$(echo "$line" | awk '{print $2}')
            echo -ne "  Time: $time   "
        fi
    done

    echo ""

    # Check output
    if [ -f "$output" ]; then
        local out_size=$(du -h "$output" | cut -f1)
        local out_bytes=$(stat -c%s "$output")
        echo ""
        echo -e "${GREEN}✓ Conversion complete!${NC}"
        echo "  Output: $output"
        echo "  Size: $out_size"
        echo ""

        # Verify file is readable
        local frame_count=$(ffprobe -v error -count_frames -select_streams v:0 -show_entries stream=nb_read_frames -of default=noprint_wrappers=1:nokey=1 "$output" 2>/dev/null)
        echo "  Frames: $frame_count"

        # Estimate play time on ESP32
        if [ -n "$frame_count" ] && [ "$frame_count" -gt 0 ]; then
            local est_secs=$((frame_count / FPS))
            local est_min=$((est_secs / 60))
            local est_sec=$((est_secs % 60))
            echo "  Est. play time: ${est_min}m ${est_sec}s"
        fi

    else
        echo -e "${RED}ERROR: Output file not created!${NC}"
        exit 1
    fi
}

# ─── Parse arguments ──────────────────────────────────────────
ROTATE=0
SQUARE=0
PREVIEW=0

if [ $# -lt 1 ]; then
    show_help
    exit 1
fi

INPUT=""
OUTPUT=""
QUALITY_OVERRIDE=0

while [ $# -gt 0 ]; do
    case "$1" in
        -h|--help)
            show_help
            exit 0
            ;;
        -w)
            DISPLAY_WIDTH="$2"; shift 2
            ;;
        -h)
            DISPLAY_HEIGHT="$2"; shift 2
            ;;
        -f)
            FPS="$2"; shift 2
            ;;
        -q)
            QUALITY="$2"; QUALITY_OVERRIDE=1; shift 2
            ;;
        -s)
            MAX_FILE_SIZE_MB="$2"; shift 2
            ;;
        --rotate)
            ROTATE=1; shift
            ;;
        --square)
            SQUARE=1; shift
            ;;
        --preview)
            PREVIEW=1; shift
            ;;
        -*)
            echo -e "${RED}Unknown option: $1${NC}"
            show_help
            exit 1
            ;;
        *)
            if [ -z "$INPUT" ]; then
                INPUT="$1"
            elif [ -z "$OUTPUT" ]; then
                OUTPUT="$1"
            fi
            shift
            ;;
    esac
done

# Defaults
if [ -z "$INPUT" ]; then
    echo -e "${RED}ERROR: No input file specified${NC}"
    show_help
    exit 1
fi

if [ -z "$OUTPUT" ]; then
    # Auto-generate output filename
    local base=$(basename "$INPUT")
    local ext="${base##*.}"
    local name="${base%.*}"
    OUTPUT="${name}_esp32.mjpeg"
fi

# Check ffmpeg
check_ffmpeg

# Echo command for preview mode
if [ $PREVIEW -eq 1 ]; then
    echo "ffmpeg -i \"$INPUT\" ... [full command shown above]"
    exit 0
fi

# Run conversion
convert_video "$INPUT" "$OUTPUT"