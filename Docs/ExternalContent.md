# Finals — External Content

Finals 저장소는 공개 저장소다. 재배포할 수 없는 외부 에셋과 그 가공본은 저장소에 넣지 않고 각 작업 환경에서 준비한다. 이 문서는 외부 에셋의 출처, 준비 방법, 원본에서 바꾼 내용을 기록한다.

## 1. 관리 원칙

| 대상 | 위치 | Git |
| --- | --- | --- |
| Finals에서 만드는 에셋 | `Content/Finals/` | 추적 |
| Lyra 에셋과 가공본 | `Content/ThirdParty/Lyra/` | 제외 (`.gitignore`) |
| 준비 스크립트, 패키지 목록, 리다이렉트 설정, 대체 클래스 | `Scripts/ExternalContent/`, `Config/`, `Source/` | 추적 |

- 제외 규칙은 업체별 폴더에 건다. 재배포할 수 있는 외부 에셋은 `Content/ThirdParty/<업체>/`에 두고 추적할 수 있다.
- Finals 에셋은 외부 에셋을 참조할 수 있다. 외부 에셋을 준비하지 않은 환경에서는 프로젝트가 열리지만 해당 참조가 누락된다.

## 2. Lyra Starter Game

| 항목 | 내용 |
| --- | --- |
| 출처 | Epic Games, Lyra Starter Game (Fab). Fab Standard License에 따라 소스 에셋은 공개 저장소에 둘 수 없다. |
| 확인한 원본 | `LyraStarterGame.uproject`의 EngineAssociation `5.9` |
| 준비 결과 | `/Game/ThirdParty/Lyra/` 아래 222개 패키지. 목록은 [`Scripts/ExternalContent/LyraContent.txt`](../Scripts/ExternalContent/LyraContent.txt) |
| 포함 범위 | `SKM_Manny`, `SK_Mannequin`, 물리 에셋, 후처리 ABP와 Control Rig, 머티리얼, `SK_Rifle`, 라이플 이동 클립 75개와 블렌드 스페이스 2개(`MM_Rifle_*`), 라이플 조준 오프셋 3개와 포즈 45개, 비무장 준비 자세 조준 오프셋 1개와 포즈 15개·기준 클립 1개(`AO_MM_Unarmed_Idle_Ready`), 이들이 참조하는 노티파이·커브 압축 설정·물리 머티리얼 |
| 제외 | AnimModifier 블루프린트(Lyra 게임 모듈 필요), Quinn(미리보기 메시로만 참조), 여성형 클립(`MF_*`), Lyra AnimBP와 레이어, 근접·수류탄 등 액션 몽타주 |

Lyra 내부의 폴더 구조는 유지한다. 예를 들어 `/Game/Characters/Heroes/Mannequin/Meshes/SKM_Manny`는 `/Game/ThirdParty/Lyra/Characters/Heroes/Mannequin/Meshes/SKM_Manny`가 된다.

### 2.1 원본에서 바꾼 내용

| 변경 | 이유 | 위치 |
| --- | --- | --- |
| 모든 패키지를 `/Game/ThirdParty/Lyra/` 아래로 이동 | 외부 에셋과 Finals 에셋의 경계 | 준비 스크립트 |
| Lyra의 Context Effect 노티파이와 설정 구조체를 `UAnimNotify_FinalsContextEffect`로 로드 | Lyra 게임 모듈 없이 발 접지 효과 데이터(태그, 소켓, 오프셋)를 보존 | `Config/DefaultEngine.ini` `[CoreRedirects]`, `Source/FinalsGame/Animation/` |
| Lyra의 태그 물리 머티리얼을 `UFinalsPhysicalMaterial`로 로드 | 머리 약점 태그(`Gameplay.Zone.WeakSpot`) 보존 | 같은 리다이렉트, `Source/FinalsGame/Physics/` |
| `AnimEffect.Footstep.Walk`, `AnimEffect.Footstep.Land`, `Gameplay.Zone.WeakSpot` 태그 등록 | 노티파이와 물리 머티리얼이 쓰는 태그 | `Config/DefaultGameplayTags.ini` |
| AnimModifier 기록 삭제 | 모디파이어 클래스가 없으므로 엔진이 로드할 때 기록만 제거한다. 모디파이어가 만든 커브와 노티파이는 클립에 남는다. | 엔진 동작 |
| `CR_Mannequin_Procedural`의 미리보기 메시를 Quinn에서 Manny로 변경 | Quinn을 준비하지 않음 | 준비 스크립트 |

대체 클래스의 프로퍼티 이름과 기본값은 Lyra와 같아야 한다. 언리얼은 클래스 기본값과 다른 값만 저장하므로, 기본값이 다르면 경고 없이 다른 값이 로드된다.

### 2.2 준비 방법

1. Fab에서 Lyra Starter Game을 받아 프로젝트를 만든다. 기본 위치는 Finals와 같은 폴더의 `LyraStarterGame`이다.
2. `FinalsEditor` 타깃을 빌드한다. 준비 과정이 Finals 모듈의 대체 클래스를 사용한다.
3. 준비 스크립트를 실행한다. 약 3분이 걸린다.

```powershell
./Scripts/ExternalContent/Prepare-LyraContent.ps1 -LyraDir '<LyraStarterGame 폴더>'
```

스크립트는 다음을 수행한다.

1. 목록의 패키지를 원래 경로 그대로 임시 프로젝트(`Saved/ExternalContent/LyraStaging`)에 복사한다. 임시 프로젝트는 Finals의 설정과 에디터 모듈을 사용하므로 리다이렉트가 적용된 상태로 로드된다.
2. 클립의 설정, 커브, 동기 마커, 노티파이, 포즈 샘플을 기록하고 패키지를 `/Game/ThirdParty/Lyra/`로 옮겨 저장한다.
3. 결과를 `Content/ThirdParty/Lyra/`에 복사한다. 기존 폴더가 있으면 멈춘다. `-Replace`를 주면 기존 폴더를 `Saved/ExternalContent/Backup-<시각>`으로 옮긴다.
4. Finals에서 모든 패키지를 다시 로드하고 블루프린트를 컴파일한 뒤, 2단계의 기록과 비교한다. 차이나 로드 오류가 있으면 실패한다.

로그와 비교 결과는 `Saved/ExternalContent/<시각>/`에 남는다. 이미 준비한 에셋을 다시 검사할 때는 `-VerifyOnly`를 사용한다.

이동 중 임시 프로젝트는 Control Rig 스켈레톤 검증 오류와 원래 경로의 사본에 대한 오류를 기록한다. 원래 경로의 사본은 복사하지 않으므로 스크립트는 이 오류만 허용한다. `/Game/ThirdParty/` 패키지에 대한 오류는 실패로 처리한다.

### 2.3 Finals에서의 사용 값

| 항목 | 값 | 근거 |
| --- | --- | --- |
| 소총 부착 | `SKM_Manny`의 `weapon_r` 본, 상대 회전 Yaw −90° | 측면 렌더링에서 총구가 전방을 향함. 다른 메시나 부착 구조에서는 다시 확인한다. |
| 캐릭터 정면 | 메시 공간 +Y. 액터 Yaw −90°에서 +X를 향한다. | 미리보기 맵 |
| 이동 클립 | 루트 모션이 들어 있고 `ForceRootLock`이 켜져 있다. 단일 재생에서는 제자리에서 움직인다. Jog 약 600 cm/s, Walk 약 300 cm/s | 클립 데이터 |
| 정밀 조준 이동 | Lyra의 `Walk` 클립은 견착 자세로 이동한다. `Jog` 클립은 총구를 낮춘 자세다. | 미리보기 맵 |
| 달리는 중의 조준 오프셋 | `AO_MM_Unarmed_Idle_Ready`. 라이플 조준 오프셋은 총을 앞으로 든 자세에만 맞는다. Lyra도 라이플을 들고 달리는 동안 이 오프셋을 쓴다. | Lyra의 `ABP_ItemAnimLayersBase`, `ABP_RifleAnimLayers` |

## 3. 미리보기 맵

`/Game/Finals/Dev/L_LyraAnimPreview`는 정식 캐릭터 없이 준비한 에셋을 확인하는 맵이다. [`Scripts/ExternalContent/BuildPreviewMap.py`](../Scripts/ExternalContent/BuildPreviewMap.py)로 다시 만들 수 있다.

- 측면 줄: 대기, 정밀 조준 대기, Walk 전진, Jog 전진·후진·좌·우. 시작 카메라 `Cam_Side`가 오른쪽에서 비춘다.
- 개별 레인: 대기, 정밀 조준 대기, Jog 전진·좌·우. 레인마다 오른쪽 어깨 카메라(`Cam_Shoulder_*`)와 손 근접 카메라(`Cam_Hands_*`)가 있다.
- 에디터에서는 카메라를 선택하고 Pilot으로 본다. `-game`에서는 콘솔 명령 `ViewActor <오브젝트 이름>`으로 카메라를 바꾼다. 오브젝트 이름은 맵 생성 로그에 나온다.
