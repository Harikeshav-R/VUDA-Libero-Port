#!/bin/bash
#SBATCH --job-name=spatial
#SBATCH --time=00:25:00
#SBATCH --gpus-per-node=1
#SBATCH --ntasks=8
#SBATCH --output=%x-%j.out
# ARCH env: sm_70 / sm_80 / sm_90
set -u
module load cuda/12.8.1
cd $SLURM_SUBMIT_DIR
BIN=bench_${ARCH}_${SLURM_JOB_ID}
nvcc -O2 -arch=$ARCH -o $BIN bench.cu -lEGL -lOpenGL -ldl -lpthread || exit 1
echo "HOST $(hostname) ARCH $ARCH"; nvidia-smi --query-gpu=name,driver_version,compute_mode,pci.bus_id,clocks.max.sm --format=csv
export GL_PCI=$(nvidia-smi --query-gpu=pci.bus_id --format=csv,noheader | head -1 | sed 's/^00000000://' | tr 'A-F' 'a-f')
echo "GL_PCI=$GL_PCI"
D=8
ep() { echo $(( $(date +%s%N) + ${1:-12}*1000000000 )); }
run() { # name; commands as separate args via functions below
  :
}
T() { echo "---- $*"; }

# baselines
T baseline hb;   E=$(ep); ./$BIN hb  $D $E hb_alone
T baseline hog;  E=$(ep); ./$BIN hog $D $E hog_alone pct=50
T baseline gl;   E=$(ep); ./$BIN gl  $D $E gl_alone 2>gl_alone.err; grep -E 'GL_RENDERER|SELECTED' gl_alone.err

# B: CUDA + CUDA, default time slicing (positive control for time-slice gaps)
T "B cuda+cuda default"; E=$(ep); ./$BIN hb $D $E B_hb & ./$BIN hog $D $E B_hog pct=50 & wait
# D: CUDA hb + GL, default
T "D cuda hb + gl, separate processes, default"; E=$(ep); ./$BIN hb $D $E D_hb & ./$BIN gl $D $E D_gl 2>/dev/null & wait
# F: same process
T "F cuda hb + gl, one process"; E=$(ep); ./$BIN both $D $E F_one 2>/dev/null
T "F2 cuda hog + gl, one process"; E=$(ep); ./$BIN bothhog $D $E F2_one pct=50 2>/dev/null

# MPS
export CUDA_MPS_PIPE_DIRECTORY=${TMPDIR:-/tmp}/mps_$SLURM_JOB_ID CUDA_MPS_LOG_DIRECTORY=${TMPDIR:-/tmp}/mpslog_$SLURM_JOB_ID
mkdir -p $CUDA_MPS_PIPE_DIRECTORY $CUDA_MPS_LOG_DIRECTORY
nvidia-cuda-mps-control -d; sleep 2; pgrep -a nvidia-cuda-mps || echo "MPS DAEMON NOT RUNNING"
# C: CUDA+CUDA under MPS, 50/50 thread percentage (positive control for spatial sharing)
T "C cuda hb(50%) + cuda hog(50%) MPS"; E=$(ep)
CUDA_MPS_ACTIVE_THREAD_PERCENTAGE=50 ./$BIN hb $D $E C_hb hbblk=4 & CUDA_MPS_ACTIVE_THREAD_PERCENTAGE=50 ./$BIN hog $D $E C_hog pct=50 & wait
# E: CUDA hb under MPS + GL outside MPS
T "E cuda hb(MPS 50%) + gl (not MPS)"; E=$(ep)
CUDA_MPS_ACTIVE_THREAD_PERCENTAGE=50 ./$BIN hb $D $E E_hb & ./$BIN gl $D $E E_gl 2>/dev/null & wait
T "E2 cuda hog(MPS 50%) + gl (not MPS)"; E=$(ep)
CUDA_MPS_ACTIVE_THREAD_PERCENTAGE=50 ./$BIN hog $D $E E2_hog pct=50 & ./$BIN gl $D $E E2_gl 2>/dev/null & wait
T "E3 gl only while MPS daemon up (does GL still work?)"; E=$(ep); ./$BIN gl $D $E E3_gl 2>/dev/null
echo quit | nvidia-cuda-mps-control; sleep 1
echo "## MPS log tail"; tail -n 15 $CUDA_MPS_LOG_DIRECTORY/control.log $CUDA_MPS_LOG_DIRECTORY/server.log 2>&1
rm -f $BIN
echo DONE
