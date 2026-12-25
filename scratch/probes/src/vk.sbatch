#!/bin/bash
#SBATCH --job-name=vkspatial
#SBATCH --time=00:20:00
#SBATCH --gpus-per-node=1
#SBATCH --ntasks=4
#SBATCH --output=%x-%j.out
# env: ARCH=sm_70|sm_80|sm_90
set -u
module load cuda/12.8.1
cd $SLURM_SUBMIT_DIR
BIN=vkbench_${SLURM_JOB_ID}
gcc -O2 -o $BIN vkbench.c -lvulkan -lpthread || exit 1
nvcc -cubin -arch=$ARCH hbk.cu -o hbk_$ARCH.cubin || exit 1
export HB_CUBIN=hbk_$ARCH.cubin
echo "HOST $(hostname) ARCH $ARCH"; nvidia-smi --query-gpu=name,driver_version --format=csv,noheader
D=8
ep() { echo $(( $(date +%s%N) + 6*1000000000 )); }
T() { echo "---- $*"; }
R() { E=$(ep); ./$BIN $D $E "$@" 2>&1 | grep -v '^using'; }

T "1 gfx alone";                    R g1 1 none 2 0
T "2 hb spv QF2 alone";             R h2 0 spv 2 0
T "3 hb cubin QF2 alone";           R h3 0 cubin 2 0
T "3b hb cubin QF0.q1 alone";       R h3b 0 cubin 0 1
T "4 gfx(QF0.q0) + hb spv QF2.q0 same device";    R s4 1 spv 2 0
T "5 gfx(QF0.q0) + hb spv QF0.q1 same device";    R s5 1 spv 0 1
T "6 gfx(QF0.q0) + hb CUBIN(NVX) QF2.q0 same device"; R s6 1 cubin 2 0
T "7 gfx(QF0.q0) + hb CUBIN(NVX) QF0.q1 same device"; R s7 1 cubin 0 1
T "8 gfx proc + hb spv proc, SEPARATE processes (control)"
E=$(ep); ./$BIN $D $E p8g 1 none 2 0 2>&1 | grep -v '^using' & ./$BIN $D $E p8h 0 spv 2 0 2>&1 | grep -v '^using' & wait
T "9 gfx proc + hb CUBIN proc, SEPARATE processes (control)"
E=$(ep); ./$BIN $D $E p9g 1 none 2 0 2>&1 | grep -v '^using' & ./$BIN $D $E p9h 0 cubin 2 0 2>&1 | grep -v '^using' & wait
rm -f $BIN
echo DONE
