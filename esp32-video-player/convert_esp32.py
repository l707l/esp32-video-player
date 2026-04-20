#!/usr/bin/env python3
"""
ESP32 Video Converter — Advanced MJPEG converter for ESP32 Cheap Yellow Display
Author: Nyx ⚡ | Based on lastoutpost workshop's project

Usage:
    python3 convert_esp32.py input.mp4 [output.mjpeg]

Advanced options:
    -w, --width      Display width (default: 240)
    -h, --height     Display height (default: 320)  
    -f, --fps         Frames per second (default: 15)
    -q, --quality    JPEG quality 1-100 (default: 85)
    -b, --bitrate     Video bitrate (auto-calculated if not set)
    -r, --rotate     Rotate video (90, 180, 270)
    --crop           Crop to fill display (center crop)
    --batch           Batch process all videos in folder
    --verbose         Show ffmpeg output
"""

import subprocess
import os
import sys
import argparse
import math
from pathlib import Path
from typing import Optional, Tuple, List

# ─── ANSI Colors ────────────────────────────────────────────────────────────────
RED = '\033[0;31m'
GREEN = '\033[0;32m'
YELLOW = '\033[1;33m'
BLUE = '\033[0;34m'
CYAN = '\033[0;36m'
BOLD = '\033[1m'
NC = '\033[0m'  # No Color


def log(msg: str, color: str = NC):
    print(f"{color}{msg}{NC}")


def info(msg: str):
    log(f"ℹ  {msg}", BLUE)


def success(msg: str):
    log(f"✅ {msg}", GREEN)


def warn(msg: str):
    log(f"⚠  {msg}", YELLOW)


def error(msg: str):
    log(f"❌ {msg}", RED)


# ─── FFmpeg helper ─────────────────────────────────────────────────────────────
def check_ffmpeg() -> bool:
    """Check if ffmpeg is installed"""
    try:
        result = subprocess.run(['ffmpeg', '-version'], 
                               capture_output=True, text=True, timeout=5)
        version_line = result.stdout.split('\n')[0]
        info(f"Found: {version_line}")
        return True
    except (subprocess.TimeoutExpired, FileNotFoundError):
        error("ffmpeg not found! Install with: sudo apt install ffmpeg")
        return False


def get_video_info(path: str) -> Optional[dict]:
    """Get video info using ffprobe"""
    try:
        cmd = [
            'ffprobe', '-v', 'error',
            '-select_streams', 'v:0',
            '-show_entries', 'stream=width,height,duration,r_frame_rate,pix_fmt',
            '-show_entries', 'format=duration,size',
            '-of', 'default=noprint_wrappers=1:nokey=1',
            path
        ]
        result = subprocess.run(cmd, capture_output=True, text=True, timeout=10)
        
        data = {}
        for line in result.stdout.strip().split('\n'):
            if '=' in line:
                key, val = line.split('=', 1)
                data[key] = val
        
        # Parse frame rate
        if 'r_frame_rate' in data:
            num, den = data['r_frame_rate'].split('/')
            data['fps'] = float(num) / float(den)
        
        return data if data else None
    except Exception as e:
        warn(f"Could not read video info: {e}")
        return None


def calculate_optimal_bitrate(duration_sec: float, max_size_mb: float) -> int:
    """Calculate bitrate to fit in target size"""
    max_bytes = max_size_mb * 1024 * 1024
    bitrate_bps = (max_bytes * 8) / duration_sec
    return int(bitrate_bps / 1000)  # kbps


def suggest_quality(width: int, height: int, fps: int) -> int:
    """Suggest JPEG quality based on resolution and fps"""
    pixels = width * height
    
    # High res + high fps = need more compression
    if pixels > 76800 and fps > 20:  # Above 240x320 at >20fps
        return 70
    elif pixels > 76800 or fps > 15:
        return 80
    else:
        return 88


# ─── Video conversion ───────────────────────────────────────────────────────────
def convert_video(
    input_path: str,
    output_path: str,
    width: int = 240,
    height: int = 320,
    fps: int = 15,
    quality: int = 85,
    bitrate: Optional[int] = None,
    rotate: int = 0,
    crop: bool = False,
    max_size_mb: float = 50.0,
    show_progress: bool = True
) -> Tuple[bool, str]:
    """
    Convert video to ESP32-compatible MJPEG
    
    Returns: (success, message)
    """
    
    if not os.path.exists(input_path):
        return False, f"Input file not found: {input_path}"
    
    # Get source info
    info_data = get_video_info(input_path)
    if not info_data:
        return False, "Could not read input video"
    
    src_width = int(info_data.get('width', 0))
    src_height = int(info_data.get('height', 0))
    duration = float(info_data.get('duration', 60))
    src_fps = info_data.get('fps', 30)
    
    info(f"Source: {src_width}x{src_height} @ {src_fps:.1f}fps, {duration:.1f}s")
    
    # Build filters
    filters = []
    
    # Rotation
    if rotate == 90:
        filters.append("transpose=1")
    elif rotate == 180:
        filters.append("rotate=PI")
    elif rotate == 270:
        filters.append("transpose=2")
    
    # Scaling
    if crop:
        # Crop to fill (center crop to match aspect ratio)
        target_w = width
        target_h = height
        aspect_src = src_width / src_height
        aspect_dst = target_w / target_h
        
        if aspect_src > aspect_dst:
            # Source wider - crop sides
            new_w = int(src_height * aspect_dst)
            offset_x = (src_width - new_w) // 2
            filters.append(f"crop={new_w}:in_h:{offset_x}:0")
        else:
            # Source taller - crop top/bottom
            new_h = int(src_width / aspect_dst)
            offset_y = (src_height - new_h) // 2
            filters.append(f"crop=in_w:{new_h}:0:{offset_y}")
    
    # Scale to fit
    scale_filter = f"scale={width}:{height}:force_original_aspect_ratio= decrease"
    filters.append(scale_filter)
    
    # Color format for ESP32 GFX library
    filters.append("format=yuv420p")
    
    filter_str = ",".join(filters)
    
    # Calculate bitrate if not provided
    if bitrate is None:
        bitrate = calculate_optimal_bitrate(duration, max_size_mb)
        info(f"Auto bitrate: {bitrate}kbps (target: {max_size_mb}MB)")
    else:
        info(f"Using bitrate: {bitrate}kbps")
    
    # FFmpeg quality: lower qscale = higher quality (inverse scale)
    # q:v 2 = very high, q:v 20 = low, q:v 31 = worst
    qscale = max(1, min(31, int((100 - quality) * 0.31 + 1)))
    
    # Build command
    cmd = [
        'ffmpeg', '-y',
        '-i', input_path,
        '-c:v', 'mjpeg',
        '-q:v', str(qscale),
        '-b:v', f"{bitrate}k",
        '-r', str(fps),
        '-an',  # No audio
        '-pix_fmt', 'yuv420p',
        '-vf', filter_str,
    ]
    
    if not show_progress:
        cmd.extend(['-loglevel', 'quiet'])
    
    cmd.append(output_path)
    
    print()
    info(f"Converting: {Path(input_path).name}")
    print(f"  → {width}x{height} @ {fps}fps, quality={quality}%")
    print(f"  → Output: {output_path}")
    print()
    
    # Run ffmpeg
    try:
        result = subprocess.run(
            cmd,
            stdout=subprocess.PIPE if not show_progress else None,
            stderr=subprocess.STDOUT if show_progress else subprocess.PIPE,
            text=True,
            timeout=600  # 10 min max
        )
        
        if result.returncode == 0:
            # Success
            out_size = os.path.getsize(output_path)
            out_mb = out_size / 1024 / 1024
            
            success(f"Done! Output: {out_mb:.2f}MB")
            
            # Verify
            out_info = get_video_info(output_path)
            if out_info:
                frames = out_info.get('nb_read_frames', '?')
                print(f"  Frames: {frames}")
                
                est_duration = int(duration)
                print(f"  Est. play time: ~{est_duration // 60}m {est_duration % 60}s")
            
            return True, output_path
        else:
            return False, f"ffmpeg failed with code {result.returncode}"
    
    except subprocess.TimeoutExpired:
        return False, "Conversion timeout (>10 minutes)"
    except Exception as e:
        return False, str(e)


# ─── Batch processing ──────────────────────────────────────────────────────────
def batch_convert(
    input_dir: str,
    output_dir: str,
    pattern: str = "*.mp4",
    **kwargs
):
    """Convert all videos in a folder"""
    input_path = Path(input_dir)
    
    videos = list(input_path.glob(pattern))
    
    if not videos:
        videos = []
        for ext in ['*.mp4', '*.avi', '*.mkv', '*.mov', '*.webm']:
            videos.extend(input_path.glob(ext))
    
    if not videos:
        warn(f"No videos found in {input_dir}")
        return
    
    info(f"Found {len(videos)} videos to convert")
    
    os.makedirs(output_dir, exist_ok=True)
    
    results = []
    for video in videos:
        output_name = f"{video.stem}_esp32.mjpeg"
        output_path = Path(output_dir) / output_name
        
        print()
        print("─" * 50)
        success(f"[{len(results)+1}/{len(videos)}] {video.name}")
        
        ok, msg = convert_video(str(video), str(output_path), **kwargs)
        results.append((video.name, ok, msg))
    
    # Summary
    print()
    print("═" * 50)
    passed = sum(1 for _, ok, _ in results if ok)
    failed = len(results) - passed
    success(f"Batch complete: {passed} ok, {failed} failed")


# ─── Main ──────────────────────────────────────────────────────────────────────
def main():
    parser = argparse.ArgumentParser(
        description="ESP32 MJPEG Video Converter for Cheap Yellow Display",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="""
Examples:
  python3 convert_esp32.py video.mp4
  python3 convert_esp32.py video.avi -w 320 -h 240 -f 20
  python3 convert_esp32.py clip.mkv -q 90 -r 90
  python3 convert_esp32.py /path/to/videos --batch -o ./output
        """
    )
    
    parser.add_argument('input', nargs='?', help='Input video file or folder')
    parser.add_argument('output', nargs='?', help='Output .mjpeg file')
    
    parser.add_argument('-w', '--width', type=int, default=240, help='Width (default: 240)')
    parser.add_argument('-h', '--height', type=int, default=320, help='Height (default: 320)')
    parser.add_argument('-f', '--fps', type=int, default=15, help='FPS (default: 15)')
    parser.add_argument('-q', '--quality', type=int, default=85, help='Quality 1-100 (default: 85)')
    parser.add_argument('-b', '--bitrate', type=int, help='Bitrate in kbps (auto-calculated if omitted)')
    parser.add_argument('-s', '--max-size', type=float, default=50.0, help='Max file size in MB (default: 50)')
    
    parser.add_argument('-r', '--rotate', type=int, choices=[0, 90, 180, 270], default=0, help='Rotation')
    parser.add_argument('--crop', action='store_true', help='Crop to fill display')
    
    parser.add_argument('--batch', action='store_true', help='Batch mode (folder)')
    parser.add_argument('-o', '--output-dir', default='./output', help='Output folder for batch')
    parser.add_argument('-p', '--pattern', default='*.mp4', help='Glob pattern for batch')
    
    parser.add_argument('-v', '--verbose', action='store_true', help='Show ffmpeg output')
    
    args = parser.parse_args()
    
    # Check ffmpeg
    if not check_ffmpeg():
        sys.exit(1)
    
    if args.batch:
        if not args.input:
            error("Specify input folder for batch mode")
            sys.exit(1)
        batch_convert(
            args.input,
            args.output_dir,
            pattern=args.pattern,
            width=args.width,
            height=args.height,
            fps=args.fps,
            quality=args.quality,
            bitrate=args.bitrate,
            max_size_mb=args.max_size,
            show_progress=args.verbose
        )
    else:
        if not args.input:
            parser.print_help()
            sys.exit(1)
        
        if not args.output:
            # Auto-generate output name
            input_path = Path(args.input)
            args.output = str(input_path.with_suffix('.mjpeg'))
        
        ok, msg = convert_video(
            args.input,
            args.output,
            width=args.width,
            height=args.height,
            fps=args.fps,
            quality=args.quality,
            bitrate=args.bitrate,
            rotate=args.rotate,
            crop=args.crop,
            max_size_mb=args.max_size,
            show_progress=True
        )
        
        if not ok:
            error(msg)
            sys.exit(1)


if __name__ == '__main__':
    main()