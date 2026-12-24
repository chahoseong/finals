workspace "Finals" "Finals 아키텍처" {
    model {
        user = person "User" "게임에 참여하는 플레이어"

        finals = softwareSystem "Finals" "멀티플레이어 3인칭 슈팅 게임" {
            client = container "Game Client" "플레이어의 입력을 처리하고 게임 세계와 상태를 시각적·청각적으로 표현한다."
            server = container "Dedicated Server" "게임 규칙에 따라 플레이어의 행동을 검증하고 게임 상태와 경기 결과를 확정한다."
        }

        user -> client "게임을 플레이한다." "키보드, 마우스"
        client -> server "플레이어의 행동을 요청한다." "Unreal Engine Networking"
        server -> client "게임 상태와 이벤트를 전달한다." "Unreal Engine Networking"

        !element client {
            clientPlayer = component "Player" "사용자의 입력을 해석하고 로컬 플레이어를 위한 UI를 초기화한다."
            clientCharacter = component "Character" "캐릭터의 행동과 상태 변화를 결정하고 서버가 확정한 상태와 동기화한다."
            camera = component "Camera" "플레이어의 시선 방향, 캐릭터의 상태 및 주변 환경에 따라 카메라의 위치, 방향, 시야각을 결정한다."
            animation = component "Animation" "캐릭터의 상태에 따라 자세와 동작을 결정하고 동작 간의 전환을 제어한다."
            ui = component "UI" "사용자 인터페이스를 구성하고 게임 정보와 시각적 피드백을 표현한다."

            clientPlayer -> clientCharacter "캐릭터에 게임플레이 명령을 전달한다." "" "ComponentRelationship"
            clientPlayer -> ui "로컬 플레이어를 위한 UI를 초기화한다." "" "ComponentRelationship"
            camera -> clientCharacter "시점을 결정하기 위해 캐릭터의 상태를 참조한다." "" "ComponentRelationship"
            animation -> clientCharacter "자세와 동작을 결정하기 위해 캐릭터의 상태를 참조한다." "" "ComponentRelationship"
            ui -> camera "시각적 피드백을 위해 시점 전환 정보를 참조한다." "" "ComponentRelationship"
        }

        user -> clientPlayer "캐릭터를 조작한다." "키보드, 마우스" "ComponentRelationship"
        clientCharacter -> server "캐릭터의 행동을 요청한다." "Unreal Engine Networking" "ComponentRelationship"
        server -> clientCharacter "서버가 확정한 캐릭터의 상태를 동기화한다." "Unreal Engine Networking" "ComponentRelationship"
    }

    views {
        container finals "OverallSystem" {
            title "Finals — Overall System"
            include user client server
            properties {
                "structurizr.metadata" "false"
            }
        }

        component client "GameClient" {
            title "Finals — Game Client"
            include user clientPlayer clientCharacter camera animation ui server
            properties {
                "structurizr.metadata" "false"
            }
        }

        styles {
            element "Element" {
                color #FFFFFF
                fontSize 26
            }
            element "Person" {
                shape Person
                background #173B5D
                width 330
                height 370
            }
            element "Container" {
                background #1168BD
                stroke #0B4884
                width 480
                height 290
            }
            element "Component" {
                shape Component
                description false
                background #FFFFFF
                color #1168BD
                stroke #1168BD
                strokeWidth 5
                width 480
                height 290
            }
            relationship "Relationship" {
                color #33495A
                dashed false
                thickness 3
                width 415
                fontSize 25
            }
            relationship "ComponentRelationship" {
                dashed true
            }
        }
    }

    configuration {
        scope softwaresystem
    }
}
