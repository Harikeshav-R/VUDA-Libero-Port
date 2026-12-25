#!/bin/bash
#SBATCH --job-name=zink
#SBATCH --time=00:08:00
#SBATCH --gpus-per-node=1
#SBATCH --ntasks=2
#SBATCH --output=%x-%j.out
module load cuda/12.8.1
cd $SLURM_SUBMIT_DIR
nvcc -O2 -arch=${ARCH:-sm_80} -o zb_$SLURM_JOB_ID bench.cu -lEGL -lOpenGL -ldl -lpthread || exit 1
export GL_PCI=$(nvidia-smi --query-gpu=pci.bus_id --format=csv,noheader | head -1 | sed 's/^00000000://' | tr 'A-F' 'a-f')
ls /usr/lib64/dri | grep -i -E 'zink|nvidia|swrast|kms' | head
echo "mesa pkgs:"; rpm -qa 2>/dev/null | grep -i -E '^mesa' | head
E=$(( $(date +%s%N) + 3*1000000000 ))
echo "--- native NVIDIA EGL"; ./zb_$SLURM_JOB_ID gl 3 $E native 2>&1 | grep -E 'RESULT|GL_RENDERER|dev|SELECTED|fail'
echo "--- Zink via Mesa EGL (surfaceless platform)"
export __EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/50_mesa.json MESA_LOADER_DRIVER_OVERRIDE=zink
E=$(( $(date +%s%N) + 3*1000000000 )); ./zb_$SLURM_JOB_ID gl 3 $E zink 2>&1 | grep -E 'RESULT|GL_RENDERER|dev|SELECTED|fail|shader|EGL'
echo "--- Zink with GALLIUM_DRIVER"
unset MESA_LOADER_DRIVER_OVERRIDE; export GALLIUM_DRIVER=zink
E=$(( $(date +%s%N) + 3*1000000000 )); ./zb_$SLURM_JOB_ID gl 3 $E zink2 2>&1 | grep -E 'RESULT|GL_RENDERER|dev|SELECTED|fail|shader|EGL'
rm -f zb_$SLURM_JOB_ID
