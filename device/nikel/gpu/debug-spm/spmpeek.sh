#!/system/bin/sh
sleep 30
/data/local/tmp/spmpeek
{
  echo "VGPU_STATUS=$(cat /sys/devices/platform/mt-pmic/BUCK_VGPU_STATUS 2>/dev/null)"
  echo "VGPU_VOLTAGE=$(cat /sys/devices/platform/mt-pmic/BUCK_VGPU_VOLTAGE 2>/dev/null)"
  echo "--- clk ---"
  grep -E 'mfg|gpupm|vgpu' /sys/kernel/debug/clk/clk_summary 2>/dev/null
  echo "--- gpufreq ---"
  cat /proc/gpufreq/gpufreq_var_dump 2>/dev/null
  cat /proc/mtk_gpufreq 2>/dev/null
} > /data/local/tmp/pmic.txt 2>&1
