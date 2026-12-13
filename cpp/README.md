# CSED331 PBL2 — Near-Best Heuristic (FFD) in C++17

비선점(non-preemptive) 주기 태스크 멀티코어 스케줄링의 **First-Fit Decreasing (FFD) + 오프셋 탐색 + 코어 통합/부하 균형 + 하한 증명 + 독립 시뮬레이션 검증기** 구현입니다.

## 파일 구성

| 파일 | 역할 |
|---|---|
| `scheduler.hpp` | 공용 자료구조(`Task`, `CorePlan`, `Plan`) 및 팀 연동 API (`heuristic`, `lowerBound`, `checkPlan`, `planToJson`) |
| `ffd.cpp` | 핵심 알고리즘 구현 (GCD 충돌 판별식, 고속 오프셋 탐색, 백트래킹 재배치, FFD, 빈 코어 통합, 부하 균형, 하한 계산, 하이퍼피리어드 검증기) |
| `main.cpp` | CLI 실행기 (`--case12` 12개 자동차 예제, `--csv` 외부 파일, `--bench` Experiment 3 대규모 벤치마크) |
| `test_ffd.cpp` | 단위 테스트 (41,616개 쌍 전수 검증, pairwise trap, 랜덤 백트래킹 대조, 12태스크 예제, 120개 랜덤 스트레스 테스트) |
| `Makefile` | 원클릭 빌드/테스트/벤치마크 |
| `ffd_heuristic.js` | 브라우저 시각화용 JS 플러그인 (`window.schedulers.heuristic` 자동 등록) |
| `PBL2_Scheduler_FFD_Demo.html` | Mariam 스타터에 비선점 오프셋 시뮬레이터·충돌 표시·JSON 로더·FFD JS를 연결한 라이브 데모 |
| `test_ffd.cjs` | Node.js 검증 테스트 (JS 출력 및 C++ `case12_plan.json` 교차 검증) |
| `.vscode/` | VS Code 빌드(`Ctrl+Shift+B`) 및 디버깅(`F5`) 설정 |

## 빌드 및 실행

```bash
make all      # ffd_scheduler, test_ffd 빌드 (-std=c++17 -O2)
make test     # 단위 테스트 실행
make run      # 12개 자동차 예제 실행 + case12_plan.json 생성
make bench    # n=50, 100, 200, 500 대규모 실험 + heuristic_scale.csv 생성
```
